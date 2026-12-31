//*****************************************
//  Copyright (c) 2026 by Stan Stringfellow
//  SPDX-License-Identifier: EPL-2.0
//*****************************************
//
// pf_BoundedInputFile.h -- AN INPUT FILE READ WHOLE WITHIN A BYTE LIMIT, OR REFUSED BY NAME. The path is opened without
// waiting (O_NONBLOCK: a FIFO with no writer cannot hold the open), and what is opened -- the descriptor, not what
// the name pointed at a moment earlier -- must be a regular file (fstat); its size is checked against the limit before
// anything is allocated. A name holding a NUL byte is refused rather than cut short at the byte.

#ifndef PF_BOUNDED_INPUT_FILE_H
#define PF_BOUNDED_INPUT_FILE_H

#include <cerrno>
#include <cstddef>
#include <cstdint>
#include <new>
#include <string>

#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>

enum class pf_InputFileOutcome
{
    Read,         // the whole file is in the output
    NotRegular,   // the name holds a NUL byte, or what it opened is not a regular file
    OpenFailed,   // the name could not be opened or its descriptor examined
    TooLarge,     // the file holds more bytes than the limit
    ReadFailed    // the file could not be read completely
};

inline const char* pf_InputFileOutcomeText(pf_InputFileOutcome outcome)
{
    switch (outcome)
    {
    case pf_InputFileOutcome::Read:       return "The input file was read.";
    case pf_InputFileOutcome::NotRegular: return "The input path must name a regular file.";
    case pf_InputFileOutcome::OpenFailed: return "The input file could not be opened.";
    case pf_InputFileOutcome::TooLarge:   return "The input file exceeds the byte limit.";
    case pf_InputFileOutcome::ReadFailed: return "The input file could not be read completely.";
    }
    return "The input file could not be read.";
}

// the file named by `path`, whole, into `output` (cleared first); `fileSize`, where given, receives the size the
// descriptor reported (for a refusal that names it)
inline pf_InputFileOutcome pf_ReadBoundedInputFile(const std::string& path, std::size_t maxBytes, std::string& output,
                                                   std::uint64_t* fileSize = nullptr)
{
    output.clear();
    if (path.empty() || path.find('\0') != std::string::npos) return pf_InputFileOutcome::NotRegular;
    int fd = -1;
    do
    {
        fd = ::open(path.c_str(), O_RDONLY | O_NONBLOCK | O_CLOEXEC);
    }
    while (fd < 0 && errno == EINTR);
    if (fd < 0) return pf_InputFileOutcome::OpenFailed;
    struct pf_DescriptorCloser
    {
        int fd;
        ~pf_DescriptorCloser() { ::close(fd); }
    } closer{fd};
    struct stat status{};
    if (::fstat(fd, &status) != 0) return pf_InputFileOutcome::OpenFailed;
    if (!S_ISREG(status.st_mode)) return pf_InputFileOutcome::NotRegular;
    if (status.st_size < 0) return pf_InputFileOutcome::ReadFailed;
    const std::uint64_t size = static_cast<std::uint64_t>(status.st_size);
    if (fileSize != nullptr) *fileSize = size;
    if (size > static_cast<std::uint64_t>(maxBytes)) return pf_InputFileOutcome::TooLarge;
    std::string text;
    try
    {
        text.resize(static_cast<std::size_t>(size));
    }
    catch (const std::bad_alloc&)
    {
        return pf_InputFileOutcome::ReadFailed;
    }
    std::size_t got = 0U;
    while (got < text.size())
    {
        const ssize_t n = ::read(fd, &text[got], text.size() - got);
        if (n < 0 && errno == EINTR) continue;
        if (n <= 0) return pf_InputFileOutcome::ReadFailed;
        got += static_cast<std::size_t>(n);
    }
    output.swap(text);
    return pf_InputFileOutcome::Read;
}

#endif
