//*****************************************
//  Copyright (c) 2026 by Stan Stringfellow
//  SPDX-License-Identifier: EPL-2.0
//*****************************************
//
// pf_ControlReplyIdentity_Tests.cpp -- the control client accepts only the reply that carries its own request's id: a reply with another id, or none, is
// refused as an error; an event is never taken for the reply. The socket calls are wrapped at link time.
#include "pf_Conductor_ControlApi.h"

#include <algorithm>
#include <cerrno>
#include <cstdint>
#include <cstring>
#include <iostream>
#include <limits>
#include <string>
#include <vector>

#include <poll.h>
#include <sys/socket.h>
#include <sys/types.h>
#include <unistd.h>

namespace
{
constexpr int pf_VirtualDescriptor = 27183;
std::string pf_ResponseTemplate;
std::string pf_ResponseBytes;
std::string pf_RequestBytes;
std::size_t pf_ReadOffset = 0U;
bool pf_Closed = false;

void pf_ReplaceToken(std::string& pf_Text, const std::string& pf_Token,
                     const std::string& pf_Value)
{
    std::size_t pf_Position = 0U;
    while ((pf_Position = pf_Text.find(pf_Token, pf_Position)) != std::string::npos)
    {
        pf_Text.replace(pf_Position, pf_Token.size(), pf_Value);
        pf_Position += pf_Value.size();
    }
}
}

extern "C" int pf_WrapSocket(int, int, int) __asm__("__wrap_socket");
extern "C" int pf_WrapConnect(int, const sockaddr*, socklen_t) __asm__("__wrap_connect");
extern "C" ssize_t pf_WrapWrite(int, const void*, std::size_t) __asm__("__wrap_write");
extern "C" ssize_t pf_WrapRead(int, void*, std::size_t) __asm__("__wrap_read");
extern "C" int pf_WrapPoll(pollfd*, nfds_t, int) __asm__("__wrap_poll");
extern "C" int pf_WrapClose(int) __asm__("__wrap_close");

extern "C" int pf_WrapSocket(int pf_Domain, int pf_Type, int pf_Protocol)
{
    static_cast<void>(pf_Domain);
    static_cast<void>(pf_Type);
    static_cast<void>(pf_Protocol);
    return pf_VirtualDescriptor;
}

extern "C" int pf_WrapConnect(int pf_Descriptor, const sockaddr* pf_Address,
                               socklen_t pf_Length)
{
    static_cast<void>(pf_Address);
    static_cast<void>(pf_Length);
    if (pf_Descriptor == pf_VirtualDescriptor) return 0;
    errno = EBADF;
    return -1;
}

extern "C" ssize_t pf_WrapWrite(int pf_Descriptor, const void* pf_Data,
                                 std::size_t pf_Size)
{
    if (pf_Descriptor != pf_VirtualDescriptor)
    {
        errno = EBADF;
        return -1;
    }
    pf_RequestBytes.append(static_cast<const char*>(pf_Data), pf_Size);
    if (pf_RequestBytes.find('\n') != std::string::npos)
    {
        pf_ControlApi::Request pf_Request;
        std::string pf_Code;
        std::string pf_Message;
        if (!pf_ControlApi::decodeRequest(pf_RequestBytes, pf_Request, pf_Code, pf_Message))
        {
            errno = EINVAL;
            return -1;
        }
        std::int64_t pf_Id = 0;
        if (!pf_Request.id.tryGetInt64(pf_Id) ||
            pf_Id == std::numeric_limits<std::int64_t>::max())
        {
            errno = EINVAL;
            return -1;
        }
        pf_ResponseBytes = pf_ResponseTemplate;
        pf_ReplaceToken(pf_ResponseBytes, "@id@", pf_Request.id.dump(-1));
        pf_ReplaceToken(pf_ResponseBytes, "@other@", std::to_string(pf_Id + 1));
    }
    return static_cast<ssize_t>(pf_Size);
}

extern "C" ssize_t pf_WrapRead(int pf_Descriptor, void* pf_Data, std::size_t pf_Size)
{
    if (pf_Descriptor != pf_VirtualDescriptor)
    {
        errno = EBADF;
        return -1;
    }
    const std::size_t pf_Count = std::min(pf_Size, pf_ResponseBytes.size() - pf_ReadOffset);
    if (pf_Count != 0U)
    {
        std::memcpy(pf_Data, pf_ResponseBytes.data() + pf_ReadOffset, pf_Count);
        pf_ReadOffset += pf_Count;
    }
    return static_cast<ssize_t>(pf_Count);
}

extern "C" int pf_WrapPoll(pollfd* pf_Descriptors, nfds_t pf_Count, int pf_Timeout)
{
    static_cast<void>(pf_Timeout);
    for (nfds_t pf_Index = 0U; pf_Index < pf_Count; ++pf_Index)
    {
        if (pf_Descriptors[pf_Index].fd != pf_VirtualDescriptor)
        {
            errno = EBADF;
            return -1;
        }
        pf_Descriptors[pf_Index].revents =
            pf_ReadOffset < pf_ResponseBytes.size() ? POLLIN : POLLHUP;
    }
    return static_cast<int>(pf_Count);
}

extern "C" int pf_WrapClose(int pf_Descriptor)
{
    if (pf_Descriptor != pf_VirtualDescriptor)
    {
        errno = EBADF;
        return -1;
    }
    pf_Closed = true;
    return 0;
}

int main()
{
    struct pf_ReplyCase
    {
        const char* pf_Name;
        const char* pf_Wire;
        bool pf_WantedAccepted;
        std::size_t pf_WantedEvents;
        bool pf_WantedClosed;
        const char* pf_WantedError;
    };
    const pf_ReplyCase pf_Cases[] = {
        {"wrong_ok", "{\"id\":@other@,\"ok\":true,\"data\":{\"model\":\"other\"}}\n", false, 0U, true, "reply id does not match the outstanding request"},
        {"missing_id", "{\"ok\":true,\"data\":{\"model\":\"other\"}}\n", false, 0U, true, "unreadable reply from the conductor: a reply must carry an \"id\""},
        {"wrong_error", "{\"id\":@other@,\"ok\":false,\"error\":{\"code\":\"run_failed\",\"message\":\"other\"}}\n", false, 0U, true, "reply id does not match the outstanding request"},
        {"wrong_event", "{\"id\":@other@,\"event\":{\"phase\":\"other\"}}\n{\"id\":@id@,\"ok\":true,\"data\":{}}\n", false, 0U, true, "reply id does not match the outstanding request"},
        {"wrong_done", "{\"id\":@other@,\"ok\":true,\"done\":true}\n", false, 0U, true, "reply id does not match the outstanding request"},
        {"matching_ok", "{\"id\":@id@,\"ok\":true,\"data\":{\"model\":\"owned\"}}\n", true, 0U, false, ""},
        {"matching_event", "{\"id\":@id@,\"event\":{\"phase\":\"owned\"}}\n{\"id\":@id@,\"ok\":true,\"data\":{}}\n", true, 1U, false, ""},
        {"matching_error", "{\"id\":@id@,\"ok\":false,\"error\":{\"code\":\"run_failed\",\"message\":\"owned\"}}\n", true, 0U, false, ""},
        {"matching_done", "{\"id\":@id@,\"ok\":true,\"done\":true}\n", true, 0U, false, ""},
        {"unknown_verb_reply", "{\"id\":@id@,\"ok\":false,\"error\":{\"code\":\"unknown_verb\",\"message\":\"unknown\"}}\n", true, 0U, false, ""},
        {"unavailable_reply", "{\"id\":@id@,\"ok\":false,\"error\":{\"code\":\"unavailable\",\"message\":\"disabled\"}}\n", true, 0U, false, ""}
    };
    int pf_Failures = 0;
    for (const pf_ReplyCase& pf_Case : pf_Cases)
    {
        pf_ResponseTemplate = pf_Case.pf_Wire;
        pf_ResponseBytes.clear();
        pf_RequestBytes.clear();
        pf_ReadOffset = 0U;
        pf_Closed = false;
        pf_ControlApi::Client pf_Client;
        std::string pf_Error;
        if (!pf_Client.connect("/p19-memory-only.sock", pf_Error)) return 2;
        pf_ControlApi::Reply pf_Reply;
        pf_Reply.errorCode = "retained";
        std::vector<pf_JsonValue> pf_Events;
        const bool pf_Accepted = pf_Client.call(
            "ping", pf_JsonValue::object(), pf_Reply, &pf_Events, pf_Error);
        const bool pf_ErrorMatches = pf_Error == pf_Case.pf_WantedError;
        const bool pf_OutputPreserved = pf_Accepted || pf_Reply.errorCode == "retained";
        std::cout << pf_Case.pf_Name << " accepted=" << static_cast<int>(pf_Accepted)
                  << " events=" << pf_Events.size()
                  << " closed=" << static_cast<int>(pf_Closed)
                  << " error_matches=" << static_cast<int>(pf_ErrorMatches)
                  << " output_preserved=" << static_cast<int>(pf_OutputPreserved) << "\n";
        if (pf_Accepted != pf_Case.pf_WantedAccepted ||
            pf_Events.size() != pf_Case.pf_WantedEvents ||
            pf_Closed != pf_Case.pf_WantedClosed || !pf_ErrorMatches || !pf_OutputPreserved)
        {
            ++pf_Failures;
        }
    }
    const char* pf_CodecIds[] = {"null", "true", "0", "\"token\"", "[]", "{}"};
    for (const char* pf_CodecId : pf_CodecIds)
    {
        pf_ControlApi::Reply pf_CodecReply;
        std::string pf_CodecError;
        const std::string pf_CodecLine = std::string("{\"id\":") + pf_CodecId
            + ",\"ok\":true,\"data\":{}}";
        const bool pf_CodecAccepted = pf_ControlApi::decodeReply(
            pf_CodecLine, pf_CodecReply, pf_CodecError);
        std::cout << "codec_id=" << pf_CodecId
                  << " accepted=" << static_cast<int>(pf_CodecAccepted) << "\n";
        if (!pf_CodecAccepted || !pf_CodecError.empty()) ++pf_Failures;
    }
    std::cout << "failures=" << pf_Failures << "\n";
    return pf_Failures == 0 ? 0 : 1;
}
