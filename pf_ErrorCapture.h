//*****************************************
//  Copyright (c) 2026 by Stan Stringfellow
//  SPDX-License-Identifier: EPL-2.0
//*****************************************

#pragma once

#include "pf_Error.h"

#include <string>

// THE FIRST NAMED CAUSE. A setup that fails inside a unit
// this caller does not own (the block plan, a compile) logs its NAMED record
// here and returns false; the caller that must publish the refusal needs that
// record, not only its own generic line. While a pf_ErrorCaptureScope is open
// on a thread, the first record of severity error or worse logged on that
// thread is copied into it -- whatever PF_LOG_LEVEL filters from stderr.
struct pf_ErrorCapture final : pf_error_detail::pf_ErrorObserver
{
    bool captured = false;
    std::string code;
    std::string category;
    std::string message;
    std::string nativeDetail;

    /** Keeps the first record of severity error or worse; never throws. */
    void observe(const pf_Error& error) noexcept override
    {
        if (!captured
            && static_cast<int>(error.severity) >= static_cast<int>(pf_ErrorSeverity::Error))
        {
            try
            {
                code = error.code;
                category = pf_error_detail::toString(error.category);
                message = pf_error_detail::trimTrailingLineBreaks(error.message);
                nativeDetail = error.context.native_detail;
                captured = true;
            }
            catch (...)
            {
            }
        }
    }
};

// Opens a first-cause capture on the current thread for its
// lifetime (pf_ErrorCapture); nested scopes restore the outer one.
class pf_ErrorCaptureScope
{
public:
    explicit pf_ErrorCaptureScope(pf_ErrorCapture& capture)
        : m_Previous(pf_error_detail::threadErrorObserver())
    {
        pf_error_detail::threadErrorObserver() = &capture;
    }

    ~pf_ErrorCaptureScope() noexcept
    {
        pf_error_detail::threadErrorObserver() = m_Previous;
    }

    pf_ErrorCaptureScope(const pf_ErrorCaptureScope&) = delete;
    pf_ErrorCaptureScope& operator=(const pf_ErrorCaptureScope&) = delete;

private:
    pf_error_detail::pf_ErrorObserver* m_Previous;
};
