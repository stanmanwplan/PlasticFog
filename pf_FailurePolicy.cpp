//*****************************************
//  Copyright (c) 2026 by Stan Stringfellow
//  SPDX-License-Identifier: EPL-2.0
//*****************************************

#include "pf_FailurePolicy.h"

#include "pf_Error.h"

#include <cctype>
#include <cstdlib>
#include <sstream>
#include <vector>

namespace
{
	std::string toLowerAscii(const std::string& text)
	{
		std::string lowered;
		lowered.reserve(text.size());
		for (std::string::size_type i = 0U; i < text.size(); i++)
		{
			lowered.push_back(static_cast<char>(
				std::tolower(static_cast<unsigned char>(text[i]))));
		}
		return lowered;
	}

	std::string trimAscii(const std::string& text)
	{
		std::string::size_type first = 0U;
		while (first < text.size()
			&& std::isspace(static_cast<unsigned char>(text[first])))
		{
			first++;
		}
		std::string::size_type last = text.size();
		while (last > first
			&& std::isspace(static_cast<unsigned char>(text[last - 1U])))
		{
			last--;
		}
		return text.substr(first, last - first);
	}

	std::vector<std::string> splitOnColon(const std::string& text)
	{
		std::vector<std::string> parts;
		std::string::size_type start = 0U;
		while (true)
		{
			const std::string::size_type at = text.find(':', start);
			if (at == std::string::npos)
			{
				parts.push_back(text.substr(start));
				break;
			}
			parts.push_back(text.substr(start, at - start));
			start = at + 1U;
		}
		return parts;
	}

	/**
	* Parses an unsigned decimal. Rejects empty text, non-digits and anything
	* that would overflow the clamp below, rather than letting strtoul's
	* saturation quietly become a configured value nobody typed.
	*/
	bool parseUnsigned(const std::string& text, unsigned int& out)
	{
		if (text.empty() || text.size() > 9U)
		{
			return false;
		}
		unsigned int value = 0U;
		for (std::string::size_type i = 0U; i < text.size(); i++)
		{
			if (!std::isdigit(static_cast<unsigned char>(text[i])))
			{
				return false;
			}
			value = (value * 10U) + static_cast<unsigned int>(text[i] - '0');
		}
		out = value;
		return true;
	}

	/**
	* The bare policy words, including the two deprecated aliases.
	* Returns false when the word is not a policy at all.
	*/
	bool policyFromWord(
		const std::string& word,
		pf_MissingSubproblemPolicy& out,
		bool& deprecated)
	{
		deprecated = false;
		if (word == "substitute") { out = pf_MissingSubproblemPolicy::Substitute; return true; }
		if (word == "retry")      { out = pf_MissingSubproblemPolicy::Retry;      return true; }
		if (word == "abort")      { out = pf_MissingSubproblemPolicy::Abort;      return true; }

		// Deprecated spellings. Accepted so that an operator who learned
		// the old vocabulary is WARNED rather than silently misconfigured, which
		// is the failure mode a hard rejection would trade for.
		if (word == "ignore")
		{
			out = pf_MissingSubproblemPolicy::Substitute;
			deprecated = true;
			return true;
		}
		if (word == "fail")
		{
			out = pf_MissingSubproblemPolicy::Abort;
			deprecated = true;
			return true;
		}
		return false;
	}
}

const char* pf_NoSolutionCauseToErrorCode(pf_NoSolutionCause cause) noexcept
{
	switch (cause)
	{
	case pf_NoSolutionCause::ReplyTimeout:    return pf_ErrorCodes::TransportTimeout;
	case pf_NoSolutionCause::WriteFailure:    return pf_ErrorCodes::TransportWriteFailed;
	case pf_NoSolutionCause::ReportedFailure: return pf_ErrorCodes::SolverInvalidResult;

	// The code a paused/stopped child actually put on the wire, echoed
	// back unchanged. A pause is not a transport fault and must never be
	// reported as one.
	case pf_NoSolutionCause::Paused:          return pf_ErrorCodes::SubproblemPaused;
	case pf_NoSolutionCause::Stopped:         return pf_ErrorCodes::CommandRejected;

	// The child never said it adopted the campaign's module.
	case pf_NoSolutionCause::ChildrenNotReady: return pf_ErrorCodes::TransportChildrenNotReady;

	// The master's budget ran out before its next wait.
	case pf_NoSolutionCause::WindowExhausted: return pf_ErrorCodes::TransportWindowExhausted;

	// The service's stop flag ended the campaign's wait.
	case pf_NoSolutionCause::ServiceStopping: return pf_ErrorCodes::TransportServiceStopping;
	}
	return pf_ErrorCodes::GeneralFailure;
}

const char* pf_NoSolutionCauseToString(pf_NoSolutionCause cause) noexcept
{
	switch (cause)
	{
	case pf_NoSolutionCause::ReplyTimeout:    return "reply_timeout";
	case pf_NoSolutionCause::WriteFailure:    return "write_failure";
	case pf_NoSolutionCause::ReportedFailure: return "reported_failure";
	case pf_NoSolutionCause::Paused:          return "paused";
	case pf_NoSolutionCause::Stopped:         return "stopped";
	case pf_NoSolutionCause::ChildrenNotReady: return "children_not_ready";
	case pf_NoSolutionCause::WindowExhausted: return "window_exhausted";
	case pf_NoSolutionCause::ServiceStopping: return "service_stopping";
	}
	return "unknown";
}

const char* pf_MissingSubproblemPolicyToString(pf_MissingSubproblemPolicy policy) noexcept
{
	switch (policy)
	{
	case pf_MissingSubproblemPolicy::Substitute: return "substitute";
	case pf_MissingSubproblemPolicy::Retry:      return "retry";
	case pf_MissingSubproblemPolicy::Abort:      return "abort";
	}
	return "unknown";
}

const char* pf_NoSolutionResolutionToString(pf_NoSolutionResolution resolution) noexcept
{
	switch (resolution)
	{
	case pf_NoSolutionResolution::Substitute: return "substitute";
	case pf_NoSolutionResolution::Retry:      return "retry";
	case pf_NoSolutionResolution::Abort:      return "abort";
	}
	return "unknown";
}

pf_NoSolutionResolution pf_ResolveNoSolution(
	const pf_MissingSubproblemPolicySpec& spec,
	pf_NoSolutionCause cause) noexcept
{
	// Ruling P1. The cause is an INPUT here, not a branch: a reply timeout, a
	// failed publish and a reported subproblem failure all arrive at this one
	// function and are answered by the CONFIGURED POLICY.
	if (spec.policy == pf_MissingSubproblemPolicy::Retry)
	{
		// The single place the cause is consulted, and only to answer "could a
		// re-publish possibly help?". Under RELIABLE transport a reply timeout
		// means the request IS delivered, and the monotonic stale-price
		// guard drops a re-publish at the same iterCount; a reported failure
		// means the peer answered and would answer identically again. Only a
		// write failure means the peer never saw the request at all.
		if (pf_MissingSubproblemPolicySpec::retryAppliesTo(cause))
		{
			return pf_NoSolutionResolution::Retry;
		}
		return (spec.retryThen == pf_MissingSubproblemPolicy::Abort)
			? pf_NoSolutionResolution::Abort
			: pf_NoSolutionResolution::Substitute;
	}

	return (spec.policy == pf_MissingSubproblemPolicy::Abort)
		? pf_NoSolutionResolution::Abort
		: pf_NoSolutionResolution::Substitute;
}

pf_NoSolutionResolution pf_AggregateResolutions(
	pf_NoSolutionResolution left,
	pf_NoSolutionResolution right) noexcept
{
	// Abort > Retry > Substitute.
	if (left == pf_NoSolutionResolution::Abort || right == pf_NoSolutionResolution::Abort)
	{
		return pf_NoSolutionResolution::Abort;
	}
	if (left == pf_NoSolutionResolution::Retry || right == pf_NoSolutionResolution::Retry)
	{
		return pf_NoSolutionResolution::Retry;
	}
	return pf_NoSolutionResolution::Substitute;
}

std::string pf_MissingSubproblemPolicySpec::toString() const
{
	if (policy != pf_MissingSubproblemPolicy::Retry)
	{
		return pf_MissingSubproblemPolicyToString(policy);
	}

	std::ostringstream text;
	text << "retry:" << retryCount << ":" << retryBackoffMilliseconds
		<< ":then=" << pf_MissingSubproblemPolicyToString(retryThen);
	return text.str();
}

bool pf_MissingSubproblemPolicySpec::parse(
	const std::string& text,
	pf_MissingSubproblemPolicySpec& out)
{
	const std::string lowered = toLowerAscii(trimAscii(text));
	if (lowered.empty())
	{
		return false;
	}

	const std::vector<std::string> parts = splitOnColon(lowered);

	pf_MissingSubproblemPolicy head = pf_MissingSubproblemPolicy::Substitute;
	bool deprecated = false;
	if (!policyFromWord(trimAscii(parts[0]), head, deprecated))
	{
		return false;
	}

	pf_MissingSubproblemPolicySpec parsed;
	parsed.policy = head;
	parsed.usedDeprecatedAlias = deprecated;

	if (head != pf_MissingSubproblemPolicy::Retry)
	{
		// Trailing components are meaningless on a non-compound policy, and
		// accepting them would let "abort:5" read as configured when the 5 does
		// nothing at all.
		if (parts.size() != 1U)
		{
			return false;
		}
		// `retryThen` is the terminal disposition of a COMPOUND policy, and
		// effectiveAfterRetry() reads it only when the head is Retry. Left at
		// the struct's price-path default of Substitute it is not a value the
		// operator wrote, yet a reader that inspects the field rather than the
		// head cannot tell that apart from a request -- which is how a spec
		// that spelled `abort` came to be refused as though it had asked for
		// Substitute. Carrying the head here states the same policy twice
		// rather than stating a second one nobody chose.
		parsed.retryThen = head;
		out = parsed;
		return true;
	}

	// retry[:N[:BACKOFF_MS]][:then=POLICY]
	for (std::vector<std::string>::size_type i = 1U; i < parts.size(); i++)
	{
		const std::string part = trimAscii(parts[i]);
		if (part.empty())
		{
			return false;
		}

		if (part.compare(0U, 5U, "then=") == 0)
		{
			pf_MissingSubproblemPolicy thenPolicy = pf_MissingSubproblemPolicy::Substitute;
			bool thenDeprecated = false;
			if (!policyFromWord(part.substr(5U), thenPolicy, thenDeprecated))
			{
				return false;
			}
			// `then` must terminate: retry-then-retry has no defined meaning and
			// would be an infinite policy rather than a compound one.
			if (thenPolicy == pf_MissingSubproblemPolicy::Retry)
			{
				return false;
			}
			parsed.retryThen = thenPolicy;
			parsed.usedDeprecatedAlias = parsed.usedDeprecatedAlias || thenDeprecated;
			continue;
		}

		unsigned int number = 0U;
		if (!parseUnsigned(part, number))
		{
			return false;
		}

		// Positional: the first number is the retry count, the second the
		// backoff. i == 1 is the count because part[0] is the word "retry".
		if (i == 1U)
		{
			// Zero retries is not "retry", it is `then` spelled the long way.
			// Rejected so a typo cannot silently disable the policy it names.
			if (number == 0U || number > 10U)
			{
				return false;
			}
			parsed.retryCount = number;
		}
		else if (i == 2U)
		{
			if (number > 60000U)
			{
				return false;
			}
			parsed.retryBackoffMilliseconds = number;
		}
		else
		{
			return false;
		}
	}

	out = parsed;
	return true;
}

// ---------------------------------------------------------------------------
// pf_FailurePolicyTable
// ---------------------------------------------------------------------------

void pf_FailurePolicyTable::setAttributePolicy(
	unsigned long long subprobServiceId,
	const pf_MissingSubproblemPolicySpec& spec)
{
	std::lock_guard<std::mutex> lock(m_Mutex);
	pf_MissingSubproblemPolicySpec stored = spec;
	stored.source = "attribute";
	m_Attributes[subprobServiceId] = stored;

	// An attribute installed after a resolution would otherwise be masked by
	// the cache for the rest of the run.
	m_Cache.erase(subprobServiceId);
}

pf_MissingSubproblemPolicySpec pf_FailurePolicyTable::resolve(
	unsigned long long subprobServiceId) const
{
	std::lock_guard<std::mutex> lock(m_Mutex);

	const std::map<unsigned long long, pf_MissingSubproblemPolicySpec>::const_iterator cached =
		m_Cache.find(subprobServiceId);
	if (cached != m_Cache.end())
	{
		return cached->second;
	}

	pf_MissingSubproblemPolicySpec resolved = resolveLocked(subprobServiceId);

	// A MID child is never substituted: the parent holds only the
	// mid's stub, a relaxation of its subtree, and pricing it reports a wrong
	// answer as an optimal one (measured on d3-state-infeasible-mid: optimal
	// 4.0 where the problem is infeasible). Applied after the whole chain, so
	// no level of it can ask for Substitute here and get it.
	bool refusedExplicitSubstitute = false;
	const std::string requestedSource = resolved.source;
	if (m_MidChildren.find(subprobServiceId) != m_MidChildren.end())
	{
		resolved = pf_ApplyMidChildRule(resolved, refusedExplicitSubstitute);
	}
	m_Cache[subprobServiceId] = resolved;

	// Logged once per subproblem per run, on first resolution, so a run can be
	// checked for which level of the chain actually decided each block.
	PF_LOG_INFO_NATIVE(
		pf_ErrorCategory::Configuration,
		pf_ErrorCodes::InvalidConfiguration,
		"subproblem_service_id=" << subprobServiceId
			<< "; policy=" << resolved.toString()
			<< "; source=" << resolved.source,
		"Resolved the missing-subproblem policy for a subproblem service.");

	if (refusedExplicitSubstitute)
	{
		std::ostringstream message;
		message << "policy substitute is invalid for mid child " << subprobServiceId
			<< ": the parent holds only the mid's stub, a relaxation of its subtree";
		PF_LOG_ERROR_NATIVE(
			pf_ErrorCategory::Configuration,
			pf_ErrorCodes::MidChildPolicyInvalid,
			"subproblem_service_id=" << subprobServiceId
				<< "; requested_source=" << requestedSource
				<< "; policy=" << resolved.toString()
				<< "; source=" << resolved.source,
			message.str());
	}

	if (resolved.usedDeprecatedAlias)
	{
		PF_LOG_WARNING_NATIVE(
			pf_ErrorCategory::Configuration,
			pf_ErrorCodes::UnsupportedOperation,
			"subproblem_service_id=" << subprobServiceId
				<< "; source=" << resolved.source,
			"A missing-subproblem policy used a deprecated Pass 2 name; 'ignore' now means "
			"'substitute' and 'fail' now means 'abort'.");
	}

	return resolved;
}

pf_MissingSubproblemPolicySpec pf_FailurePolicyTable::resolveLocked(
	unsigned long long subprobServiceId) const
{
	// 1. Per-subproblem attribute from the problem definition.
	const std::map<unsigned long long, pf_MissingSubproblemPolicySpec>::const_iterator attribute =
		m_Attributes.find(subprobServiceId);
	if (attribute != m_Attributes.end())
	{
		return attribute->second;
	}

	// 2. Per-subproblem environment override, PF_SUBPROB_POLICY_<serviceId>.
	{
		std::ostringstream variableName;
		variableName << "PF_SUBPROB_POLICY_" << subprobServiceId;
		const std::string name = variableName.str();
		const char* const raw = std::getenv(name.c_str());
		if (raw != nullptr && raw[0] != '\0')
		{
			pf_MissingSubproblemPolicySpec parsed;
			if (pf_MissingSubproblemPolicySpec::parse(raw, parsed))
			{
				parsed.source = "env:" + name;
				return parsed;
			}
			PF_LOG_WARNING_NATIVE(
				pf_ErrorCategory::Configuration,
				pf_ErrorCodes::InvalidConfiguration,
				"variable=" << name << "; value=" << raw,
				"A per-subproblem policy override could not be parsed; the next level of the "
				"precedence chain is used instead.");
		}
	}

	// 3. Whole-run environment override.
	{
		const char* const raw = std::getenv("PF_MISSING_SUBPROB_POLICY");
		if (raw != nullptr && raw[0] != '\0')
		{
			pf_MissingSubproblemPolicySpec parsed;
			if (pf_MissingSubproblemPolicySpec::parse(raw, parsed))
			{
				parsed.source = "env:PF_MISSING_SUBPROB_POLICY";
				return parsed;
			}
			PF_LOG_WARNING_NATIVE(
				pf_ErrorCategory::Configuration,
				pf_ErrorCodes::InvalidConfiguration,
				"variable=PF_MISSING_SUBPROB_POLICY; value=" << raw,
				"The whole-run policy override could not be parsed; the built-in default is "
				"used instead.");
		}
	}

	// 4. Built-in default.
	pf_MissingSubproblemPolicySpec fallback;
	fallback.policy = pf_MissingSubproblemPolicy::Substitute;
	fallback.source = "default";
	return fallback;
}

void pf_FailurePolicyTable::setMidChildren(const std::set<unsigned long long>& midChildServiceIds)
{
	std::lock_guard<std::mutex> lock(m_Mutex);
	m_MidChildren = midChildServiceIds;
	m_Cache.clear();
}

bool pf_FailurePolicyTable::substituteRoundSkipEnabled()
{
	// Resolved once per process: every round of every solve must be judged
	// against the same rule, and a function-local static's initialisation is
	// thread-safe.
	static const bool enabled = []() -> bool
	{
		const char* const raw = std::getenv("PF_SUBSTITUTE_ROUND_SKIP");
		if (raw == nullptr || raw[0] == '\0')
		{
			return true;
		}
		const std::string lowered = toLowerAscii(trimAscii(raw));
		if (lowered == "0" || lowered == "false" || lowered == "off" || lowered == "no")
		{
			return false;
		}
		return true;
	}();
	return enabled;
}

void pf_FailurePolicyTable::clearCacheForTest()
{
	std::lock_guard<std::mutex> lock(m_Mutex);
	m_Cache.clear();
}

bool pf_PolicyIsValidForResourceChild(pf_MissingSubproblemPolicy policy) noexcept
{
	// An exhaustive switch rather than a single inequality, for the reason
	// retryAppliesTo() is one: adding a policy must be a
	// compile-time question here rather than a silent inheritance of "valid".
	switch (policy)
	{
	case pf_MissingSubproblemPolicy::Substitute: return false;
	case pf_MissingSubproblemPolicy::Abort:      return true;
	case pf_MissingSubproblemPolicy::Retry:      return true;
	}
	return true;
}

const char* pf_ResourceSubstituteRefusalText() noexcept
{
	return "A resource-directed boundary cannot use the 'substitute' policy: there is no "
	       "honest local surrogate for a cut, so substituting one would report a wrong "
	       "answer as an optimal one rather than as a degraded one. Use 'abort' (the "
	       "default) or 'retry'.";
}

pf_MissingSubproblemPolicySpec pf_ApplyResourceChildRule(
	const pf_MissingSubproblemPolicySpec& resolved,
	bool& forced)
{
	// Both fields, whatever the head: parse() carries a non-Retry head into
	// retryThen, so a spec that spelled `abort` holds Abort there and passes.
	const bool headIsValid = pf_PolicyIsValidForResourceChild(resolved.policy);
	const bool terminalIsValid = pf_PolicyIsValidForResourceChild(resolved.retryThen);
	forced = !headIsValid || !terminalIsValid;
	if (!forced)
	{
		return resolved;
	}

	pf_MissingSubproblemPolicySpec ruled = resolved;
	if (!headIsValid)
	{
		ruled.policy = pf_MissingSubproblemPolicy::Abort;
	}
	ruled.retryThen = pf_MissingSubproblemPolicy::Abort;
	ruled.source = "resource_default";
	return ruled;
}

pf_MissingSubproblemPolicySpec pf_ApplyMidChildRule(
	const pf_MissingSubproblemPolicySpec& resolved,
	bool& refusedExplicitSubstitute)
{
	refusedExplicitSubstitute = false;

	// retryThen is meaningful only under Retry: every spec carries one, and an
	// `abort` spec's unused Substitute tail must not be read as a request.
	const bool headIsValid = pf_PolicyIsValidForMidChild(resolved.policy);
	const bool tailIsValid = resolved.policy != pf_MissingSubproblemPolicy::Retry
		|| pf_PolicyIsValidForMidChild(resolved.retryThen);
	if (headIsValid && tailIsValid)
	{
		return resolved;
	}

	pf_MissingSubproblemPolicySpec forced = resolved;
	forced.retryThen = pf_MissingSubproblemPolicy::Abort;
	if (!headIsValid)
	{
		forced.policy = pf_MissingSubproblemPolicy::Abort;
		forced.source = "mid_default";
		refusedExplicitSubstitute = (resolved.source != "default");
	}
	return forced;
}

std::string pf_MidNoIncumbentMessage(
	const std::string& innerStatus,
	long long iterations,
	const std::string& policy,
	int bound)
{
	std::ostringstream message;
	message << pf_ErrorCodes::MidNoIncumbent
		<< ": the inner campaign ended with no feasible incumbent, so the mid publishes no column"
		<< " (inner_status=" << innerStatus
		<< ", iterations=" << iterations
		<< ", policy=" << policy
		<< ", bound=" << bound
		<< ", incumbent=none)";
	return message.str();
}

pf_MissingSubproblemPolicySpec pf_ApplyChildrenNotReadyDefault(
	const pf_MissingSubproblemPolicySpec& resolved)
{
	if (resolved.source != "default")
	{
		return resolved;
	}
	pf_MissingSubproblemPolicySpec forced = resolved;
	forced.policy = pf_MissingSubproblemPolicy::Abort;
	forced.retryThen = pf_MissingSubproblemPolicy::Abort;
	forced.source = "children_not_ready_default";
	return forced;
}

bool pf_PolicyIsValidForMidChild(pf_MissingSubproblemPolicy policy) noexcept
{
	// Exhaustive for pf_PolicyIsValidForResourceChild's reason: a policy added
	// later must be answered here deliberately rather than inherit "valid".
	switch (policy)
	{
	case pf_MissingSubproblemPolicy::Substitute: return false;
	case pf_MissingSubproblemPolicy::Abort:      return true;
	case pf_MissingSubproblemPolicy::Retry:      return true;
	}
	return true;
}
