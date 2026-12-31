//*****************************************
//  Copyright (c) 2026 by Stan Stringfellow
//  SPDX-License-Identifier: EPL-2.0
//*****************************************
//
// THE CONTROL API.
//
// The wire between the thin `pf` CLI and the resident pf_Conductor: a
// Unix-domain socket carrying ONE JSON OBJECT PER LINE in each direction.
//
// Everything in this file is transport-neutral in the DDS sense -- it links
// pf_Json and nothing else -- so the framing, the verb table, the error
// vocabulary, the lock discipline and the capabilities document can all be
// unit-tested without a socket, without a catalog, and without a running
// constellation.  That is deliberate: a protocol whose only test is an
// end-to-end lane is a protocol whose failures all look like lane failures.
//
// FRAMING.  One line, one object, newline-terminated, compact (pf_Json's
// deterministic serialization with lexical key order).  A line is never
// pretty-printed on the wire: a reader that splits on '\n' has to be able to
// trust that a newline ends a message.
//
//   request   {"v":1,"id":<any JSON>,"verb":"...","args":{...}}
//   ok        {"id":...,"ok":true,"data":{...}}
//   error     {"id":...,"ok":false,"error":{"code":"...","message":"..."}}
//   event     {"id":...,"event":{...}}          streaming verbs only
//   done      {"id":...,"ok":true,"done":true}  terminates a streaming verb
//
// The id is echoed back BYTE FOR BYTE as the client sent it, whatever JSON
// type it had.  Rewriting a client's correlation token into the server's
// preferred type is how a client stops being able to match a reply to its
// request.
//
// UNKNOWN VERB is an error with code "unknown_verb", never a silent no-op.
// A VERSION MISMATCH ("v" absent or not 1) is an error with code
// "version_mismatch" and is decided before the verb is even looked at: a
// client speaking a protocol this build does not know is not a client whose
// verb should be guessed at.

#pragma once

#include "pf_Json.h"

#include <string>
#include <vector>

namespace pf_ControlApi
{

/** The only protocol version this build speaks. */
constexpr int kProtocolVersion = 1;

//---------------------------------------------------------------------------
// The error vocabulary.  Closed, and spelled once.
//---------------------------------------------------------------------------
extern const char* const kErrorUnknownVerb;       // the verb is not in the table
extern const char* const kErrorVersionMismatch;   // "v" is absent or is not 1
extern const char* const kErrorBadRequest;        // malformed line, or bad args
extern const char* const kErrorNotFound;          // no revision / run matched
extern const char* const kErrorAmbiguous;         // several candidates matched
extern const char* const kErrorInvalidDocument;   // the document is refused
extern const char* const kErrorRunFailed;         // the submission itself failed
extern const char* const kErrorUnavailable;       // the conductor is not configured for this
extern const char* const kErrorInternal;          // anything the daemon did not expect

//---------------------------------------------------------------------------
// Messages
//---------------------------------------------------------------------------

struct Request
{
    int version = 0;
    pf_JsonValue id;
    std::string verb;
    pf_JsonValue args;
};

struct Reply
{
    enum class Kind
    {
        Ok,
        Error,
        Event
    };

    pf_JsonValue id;
    Kind kind = Kind::Ok;
    bool done = false;

    pf_JsonValue data;     // Kind::Ok
    pf_JsonValue event;    // Kind::Event
    std::string errorCode; // Kind::Error
    std::string errorMessage;
    pf_JsonValue errorDetail; // Kind::Error, extra fields inside "error"
};

std::string encodeRequest(const Request& request);

/**
 * Decode one line.  Returns false with a code from the vocabulary above and a
 * human message on any malformed input; the caller answers with that code
 * rather than closing the connection, because a client that sent one bad line
 * is still a client.
 */
bool decodeRequest(
    const std::string& line,
    Request& request,
    std::string& errorCode,
    std::string& errorMessage);

std::string encodeOk(const pf_JsonValue& id, const pf_JsonValue& data);
std::string encodeDone(const pf_JsonValue& id);
std::string encodeEvent(const pf_JsonValue& id, const pf_JsonValue& event);
std::string encodeError(
    const pf_JsonValue& id,
    const std::string& code,
    const std::string& message);

/** As above, with extra members merged into the "error" object (candidates, exit codes). */
std::string encodeError(
    const pf_JsonValue& id,
    const std::string& code,
    const std::string& message,
    const pf_JsonValue& detail);

bool decodeReply(const std::string& line, Reply& reply, std::string& error);

//---------------------------------------------------------------------------
// Where the socket lives
//---------------------------------------------------------------------------

/** $PF_CONDUCTOR_SOCK when set and non-empty, else $HOME/.plasticfog/conductor.sock. */
std::string socketPath();

/** The single-instance lock that guards one socket path. */
std::string lockPathFor(const std::string& socketPath);

/**
 * Create the socket's directory with mode 0700.  The mode is CHMODDED rather
 * than passed to mkdir, because mkdir honours the umask and a world-readable
 * control socket directory would be a decision made by omission.  (Same rule
 * pf_Catalog applies to $HOME/.plasticfog; see its header.)
 */
bool ensureRuntimeDirectory(const std::string& socketPath, std::string& error);

//---------------------------------------------------------------------------
// The verb table
//---------------------------------------------------------------------------

/** Every verb v1 answers, in a stable order. */
const std::vector<std::string>& knownVerbs();

bool isKnownVerb(const std::string& verb);

/**
 * Verbs that are NAMED but not served by this build.  They answer
 * "unknown_verb" exactly as a typo does: a verb this build does not implement
 * is not a verb it half-implements.  The predicate exists so the capabilities
 * document can list them rather than leave a caller to discover them by
 * guessing.  THE LIST IS EMPTY IN THIS BUILD.
 */
bool isDeferredVerb(const std::string& verb);

/** Deferred verb prefixes, for the capabilities document. */
const std::vector<std::string>& deferredVerbPrefixes();

//---------------------------------------------------------------------------
// Autostart
//---------------------------------------------------------------------------

enum class Autostart
{
    Connect,    // a socket is already there: just connect
    Spawn,      // no socket, autostart permitted: start a conductor
    Suppressed  // no socket, --no-autostart: fail and say so
};

/** Pure, so the CLI's autostart rule is a unit test rather than a lane. */
Autostart autostartDecision(bool socketPresent, bool noAutostart);

//---------------------------------------------------------------------------
// Capabilities
//---------------------------------------------------------------------------

/**
 * What this build can execute, sourced from workbench knowledge and from the
 * CURRENT refusal state (docs/design/workbench_contract.md section 3).  Every
 * refused entry names the inventory entry that retires it, so the document is a map of
 * the ratchet and not just a feature list.  Deterministic: the same bytes on
 * every invocation of the same build.
 */
pf_JsonValue capabilitiesDocument();

//---------------------------------------------------------------------------
// Single instance
//---------------------------------------------------------------------------

/**
 * An flock-based single-instance lock with STALE DETECTION.
 *
 * The lock is the kernel's, not the file's contents: flock is released when
 * the holding process dies however it dies, so a conductor that is SIGKILLed
 * leaves a lock file whose bytes still name it and whose lock is free.  That
 * is exactly the stale case, and it is reported (wasStale/stalePid) rather
 * than silently overwritten -- an operator who sees a conductor start after a
 * crash should be told a crash happened.
 */
class Lock
{
public:
    Lock();
    ~Lock();

    Lock(const Lock&) = delete;
    Lock& operator=(const Lock&) = delete;

    bool acquire(const std::string& lockPath, std::string& error);

    /**
     * Rewrite the held lock's payload with the CALLING
     * process's pid.  flock belongs to the open file description, so a lock
     * taken before fork() is still held by the child; only the bytes still
     * name the parent.  The daemon calls this after setsid and its second
     * fork, so the file names the process that exists.  False, with a
     * diagnosis, when the lock is not held or the write fails.
     */
    bool recordOwner(std::string& error);

    bool held() const noexcept;
    bool heldByAnother() const noexcept;
    long otherPid() const noexcept;
    bool wasStale() const noexcept;
    long stalePid() const noexcept;

    void release();

private:
    int m_Fd = -1;
    std::string m_Path;
    bool m_Held = false;
    bool m_HeldByAnother = false;
    bool m_WasStale = false;
    long m_OtherPid = 0;
    long m_StalePid = 0;
};

//---------------------------------------------------------------------------
// Endpoints
//---------------------------------------------------------------------------

/** Server side: bind, chmod 0600, listen. */
class Listener
{
public:
    Listener();
    ~Listener();

    Listener(const Listener&) = delete;
    Listener& operator=(const Listener&) = delete;

    /**
     * Bind and listen.  A socket file left behind by a dead conductor is
     * unlinked first -- but ONLY after a connect() to it has been refused, so
     * a live conductor's socket is never removed by a second one racing it.
     * The caller is expected to hold the Lock already.
     */
    bool listen(const std::string& socketPath, std::string& error);

    /** Wait up to timeoutMs for a connection.  -1 means "nothing arrived". */
    int acceptOne(int timeoutMs);

    int fd() const noexcept;
    const std::string& path() const noexcept;

    /** Close and unlink.  Idempotent. */
    void close();

private:
    int m_Fd = -1;
    std::string m_Path;
};

/** Client side: connect, one request at a time, replies read as lines. */
class Client
{
public:
    Client();
    ~Client();

    Client(const Client&) = delete;
    Client& operator=(const Client&) = delete;

    bool connect(const std::string& socketPath, std::string& error);
    void close();
    bool connected() const noexcept;

    /**
     * Send one request and read until a terminal reply (ok or error).  Event
     * lines are appended to events when the pointer is non-null and dropped
     * otherwise.  Returns false only on a TRANSPORT failure; a well-formed
     * error reply is returned through reply with kind Error.
     */
    bool call(
        const std::string& verb,
        const pf_JsonValue& args,
        Reply& reply,
        std::vector<pf_JsonValue>* events,
        std::string& error);

    /** Does something exist at this path, whether or not it answers? */
    static bool socketPresent(const std::string& socketPath);

    /** Does a conductor answer at this path at this moment? */
    static bool socketAnswers(const std::string& socketPath);

private:
    int m_Fd = -1;
    std::string m_Buffer;
    long long m_NextId = 1;
};

//---------------------------------------------------------------------------
// Line I/O.  Exposed because both endpoints need exactly this and a second
// copy would be a second place for the framing to drift.
//---------------------------------------------------------------------------

/** Write every byte, retrying short writes.  False on any error. */
bool writeAll(int fd, const std::string& data);

/**
 * Read one newline-terminated line, buffering whatever else arrived.  Returns
 * 1 on a line, 0 on timeout, -1 on EOF or error.
 */
int readLine(int fd, std::string& buffer, std::string& line, int timeoutMs);

} // namespace pf_ControlApi
