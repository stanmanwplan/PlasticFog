//*****************************************
//  Copyright (c) 2026 by Stan Stringfellow
//  SPDX-License-Identifier: EPL-2.0
//*****************************************

#pragma once

#include <string>
#include <string_view>

/**
 * Small, dependency-free hashing helpers used by the generalized problem-input
 * layer.  Hashes are lowercase hexadecimal strings.
 */
namespace pf_Hash
{

/** Return the SHA-256 digest of input as 64 lowercase hexadecimal digits. */
std::string sha256(std::string_view input);

/** True only for a canonical 64-character lowercase hexadecimal SHA-256. */
bool isSha256(std::string_view value) noexcept;

} // namespace pf_Hash
