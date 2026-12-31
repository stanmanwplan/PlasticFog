//*****************************************
//  Copyright (c) 2026 by Stan Stringfellow
//  SPDX-License-Identifier: EPL-2.0
//*****************************************
//
// pf_OracleDump.h -- the oracle dump's sidecar (pf.oracle.dump_dir): a placed root writes its fused LP as MPS and a
// JSON sidecar beside it. Every string the sidecar carries (the MPS path, a column name) is written as a JSON string
// literal, and the sidecar is written whole or not at all: a file that cannot be opened or written is one record and
// no success line.

#ifndef PF_ORACLE_DUMP_H
#define PF_ORACLE_DUMP_H

#include "pf_Json.h"

#include <fstream>
#include <string>

/** A string as a JSON string literal (quoted, with every quote, backslash and control character escaped). */
inline std::string pf_OracleDumpJsonString(const std::string& text)
{
    return pf_JsonValue(text).dump();
}

/**
 * Writes the sidecar's text to `path`, flushes it and reads the stream's state: true when every byte reached the file.
 * On false, `why` names what failed (`not_opened` or `not_written`); the caller then writes no success record.
 */
inline bool pf_OracleDumpWriteSidecar(const std::string& path, const std::string& text, std::string& why)
{
    std::ofstream out(path, std::ios::binary | std::ios::trunc);
    if (!out.is_open())
    {
        why = "not_opened";
        return false;
    }
    out << text;
    out.flush();
    if (!out.good())
    {
        why = "not_written";
        return false;
    }
    out.close();
    if (out.fail())
    {
        why = "not_written";
        return false;
    }
    why.clear();
    return true;
}

#endif // PF_ORACLE_DUMP_H
