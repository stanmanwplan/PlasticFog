//*****************************************
//  Copyright (c) 2026 by Stan Stringfellow
//  SPDX-License-Identifier: EPL-2.0
//*****************************************
//
// pf_ImpliedBounds.h -- the bounds that a set of rows and the other columns' bounds imply for each column: values that
// hold at every point satisfying the rows and the bounds, never estimates of them, with the tagged rows each one used.

#ifndef PF_IMPLIED_BOUNDS_H
#define PF_IMPLIED_BOUNDS_H

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <vector>

#if defined(__FAST_MATH__)
#error "pf_ImpliedBounds requires IEEE floating-point arithmetic"
#endif

static_assert(std::numeric_limits<double>::is_iec559
    && std::numeric_limits<double>::radix == 2
    && std::numeric_limits<double>::digits == 53,
    "pf_ImpliedBounds requires IEEE binary64");

namespace pf_implied_detail
{
/** An end at or beyond 1e20 in magnitude, or one that is not a number, is no bound. */
inline bool pf_isOpen(double pf_value) { return !(std::fabs(pf_value) < 1.0e20); }

/** One step of one unit in the last place toward minus infinity: below every value a rounding to nearest came from. */
inline double pf_down(double pf_value) { return std::nextafter(pf_value, -std::numeric_limits<double>::infinity()); }

/** One step of one unit in the last place toward plus infinity. */
inline double pf_up(double pf_value) { return std::nextafter(pf_value, std::numeric_limits<double>::infinity()); }
} // namespace pf_implied_detail

/**
 * Tightens each column's bounds to what the rows and the other columns' bounds imply.
 *
 * For a row with sides [L, U] and a column j of its support with coefficient a,
 *     a x_j = (the row's activity) - (the sum over the other columns k of a_k x_k),
 * so wherever the activity lies within the sides and every other column within its bounds,
 *     a x_j >= L - (the largest the others' sum can be)   and   a x_j <= U - (the smallest it can be),
 * where those ends are finite. The tightest end over the column's support bounds x_j at every such point. A round
 * forms every row's activity range from the columns' current bounds and tightens every column from it; the next round
 * starts from the tightened bounds, so a bound travels along a chain of columns one link a round. Rounds stop when one
 * tightens nothing, or after `pf_maxRounds`.
 *
 * Every product, sum, difference and quotient is moved one unit in the last place outward after it is rounded, so
 * each value returned is a bound and not an estimate of one. A bound is only ever tightened; an end that stays at or
 * beyond 1e20 in magnitude is no bound.
 *
 * The matrix is given by columns: column j's entries are `pf_index[e]`, `pf_element[e]` for e in
 * [pf_start[j], pf_start[j] + pf_length[j]); an entry whose row is outside [0, pf_rows) is ignored.
 * `pf_lower` and `pf_upper` hold the columns' own bounds on entry and the implied bounds on return.
 *
 * THE TAGS (optional). Where `pf_rowTag` is given, row i carries the tag pf_rowTag[i] in [0, pf_tags), or -1 for none,
 * and `pf_lowerTags` / `pf_upperTags` return, for each column, the set of tags its bound on that side is derived
 * through: the row that gave the bound, and every row that gave a bound of another column of that row, round by round.
 * A set is `pf_ImpliedTagWords(pf_tags)` words of bits, column j's at [j x words, (j + 1) x words). The set may name a
 * tag the bound did not need -- a row's set is the union over all its columns -- never omit one it did. A column's own
 * bound carries no tag.
 * Returns the number of rounds that tightened a bound.
 */
inline std::size_t pf_ImpliedTagWords(int pf_tags) { return (pf_tags > 0) ? (static_cast<std::size_t>(pf_tags) + 63U) / 64U : 0U; }

/** True where tag t is in the set of column j (one side's sets, as pf_ImplyColumnBounds returns them). */
inline bool pf_ImpliedHasTag(const std::vector<std::uint64_t>& pf_sets, std::size_t pf_words, int pf_j, int pf_t)
{
    const std::size_t pf_at = static_cast<std::size_t>(pf_j) * pf_words + static_cast<std::size_t>(pf_t) / 64U;
    return pf_at < pf_sets.size() && ((pf_sets[pf_at] >> (static_cast<unsigned>(pf_t) % 64U)) & 1U) != 0U;
}

template <class pf_Start>
inline int pf_ImplyColumnBounds(int pf_columns, int pf_rows, const pf_Start* pf_start, const int* pf_length,
                                const int* pf_index, const double* pf_element, const double* pf_rowLower,
                                const double* pf_rowUpper, double* pf_lower, double* pf_upper, int pf_maxRounds,
                                const int* pf_rowTag = nullptr, int pf_tags = 0,
                                std::vector<std::uint64_t>* pf_lowerTags = nullptr,
                                std::vector<std::uint64_t>* pf_upperTags = nullptr)
{
    using pf_implied_detail::pf_down;
    using pf_implied_detail::pf_isOpen;
    using pf_implied_detail::pf_up;
    const bool pf_tagged = pf_rowTag != nullptr && pf_tags > 0 && pf_lowerTags != nullptr && pf_upperTags != nullptr;
    const std::size_t pf_words = pf_tagged ? pf_ImpliedTagWords(pf_tags) : 0U;
    if (pf_tagged)
    {
        pf_lowerTags->assign(static_cast<std::size_t>(std::max(pf_columns, 0)) * pf_words, 0U);
        pf_upperTags->assign(static_cast<std::size_t>(std::max(pf_columns, 0)) * pf_words, 0U);
    }
    if (pf_columns <= 0 || pf_rows <= 0) return 0;
    const std::size_t pf_n = static_cast<std::size_t>(pf_rows);
    // each row's activity range: a lower bound of the sum of its terms' low ends that are finite and an upper bound of
    // the sum of their high ends, with the number of terms whose end is open (or whose product is not finite)
    std::vector<double> pf_sumLow(pf_n), pf_sumHigh(pf_n);
    std::vector<int> pf_openLow(pf_n), pf_openHigh(pf_n);
    // and, where tags are kept, the union of the tags of the bounds each sum is formed from
    std::vector<std::uint64_t> pf_rowLowTags(pf_tagged ? pf_n * pf_words : 0U), pf_rowHighTags(pf_tagged ? pf_n * pf_words : 0U);
    // the term a x over [lower, upper]: its low end is a times the lower bound where a > 0, times the upper where a < 0
    const auto pf_lowEnd = [&](int pf_j, double pf_a) -> double { return (pf_a > 0.0) ? pf_lower[pf_j] : pf_upper[pf_j]; };
    const auto pf_highEnd = [&](int pf_j, double pf_a) -> double { return (pf_a > 0.0) ? pf_upper[pf_j] : pf_lower[pf_j]; };
    const auto pf_merge = [&](std::vector<std::uint64_t>& pf_into, std::size_t pf_intoAt,
                              const std::vector<std::uint64_t>& pf_from, std::size_t pf_fromAt)
    {
        for (std::size_t pf_w = 0U; pf_w < pf_words; pf_w++) pf_into[pf_intoAt + pf_w] |= pf_from[pf_fromAt + pf_w];
    };
    int pf_tightening = 0;
    std::vector<std::uint64_t> pf_newLowerTags(pf_words), pf_newUpperTags(pf_words);
    for (int pf_round = 0; pf_round < pf_maxRounds; pf_round++)
    {
        std::fill(pf_sumLow.begin(), pf_sumLow.end(), 0.0);
        std::fill(pf_sumHigh.begin(), pf_sumHigh.end(), 0.0);
        std::fill(pf_openLow.begin(), pf_openLow.end(), 0);
        std::fill(pf_openHigh.begin(), pf_openHigh.end(), 0);
        std::fill(pf_rowLowTags.begin(), pf_rowLowTags.end(), 0U);
        std::fill(pf_rowHighTags.begin(), pf_rowHighTags.end(), 0U);
        for (int pf_j = 0; pf_j < pf_columns; pf_j++)
        {
            for (pf_Start pf_e = pf_start[pf_j]; pf_e < pf_start[pf_j] + static_cast<pf_Start>(pf_length[pf_j]); pf_e++)
            {
                const int pf_i = pf_index[pf_e];
                const double pf_a = pf_element[pf_e];
                if (pf_i < 0 || pf_i >= pf_rows || pf_a == 0.0) continue;
                const std::size_t pf_r = static_cast<std::size_t>(pf_i);
                if (!std::isfinite(pf_a)) { pf_openLow[pf_r]++; pf_openHigh[pf_r]++; continue; }
                const double pf_low = pf_lowEnd(pf_j, pf_a), pf_high = pf_highEnd(pf_j, pf_a);
                const double pf_lowTerm = pf_isOpen(pf_low) ? 0.0 : pf_a * pf_low;
                const double pf_highTerm = pf_isOpen(pf_high) ? 0.0 : pf_a * pf_high;
                if (pf_isOpen(pf_low) || !std::isfinite(pf_lowTerm)) pf_openLow[pf_r]++;
                else
                {
                    pf_sumLow[pf_r] = pf_down(pf_sumLow[pf_r] + pf_down(pf_lowTerm));
                    if (pf_tagged) pf_merge(pf_rowLowTags, pf_r * pf_words, (pf_a > 0.0) ? *pf_lowerTags : *pf_upperTags, static_cast<std::size_t>(pf_j) * pf_words);
                }
                if (pf_isOpen(pf_high) || !std::isfinite(pf_highTerm)) pf_openHigh[pf_r]++;
                else
                {
                    pf_sumHigh[pf_r] = pf_up(pf_sumHigh[pf_r] + pf_up(pf_highTerm));
                    if (pf_tagged) pf_merge(pf_rowHighTags, pf_r * pf_words, (pf_a > 0.0) ? *pf_upperTags : *pf_lowerTags, static_cast<std::size_t>(pf_j) * pf_words);
                }
            }
        }
        bool pf_tightened = false;
        for (int pf_j = 0; pf_j < pf_columns; pf_j++)
        {
            double pf_newLower = pf_lower[pf_j], pf_newUpper = pf_upper[pf_j];
            int pf_lowerFrom = -1, pf_upperFrom = -1;     // the row each new bound came from, and from which of its sums
            bool pf_lowerFromLowSum = false, pf_upperFromLowSum = false;
            for (pf_Start pf_e = pf_start[pf_j]; pf_e < pf_start[pf_j] + static_cast<pf_Start>(pf_length[pf_j]); pf_e++)
            {
                const int pf_i = pf_index[pf_e];
                const double pf_a = pf_element[pf_e];
                if (pf_i < 0 || pf_i >= pf_rows || pf_a == 0.0 || !std::isfinite(pf_a)) continue;
                const std::size_t pf_r = static_cast<std::size_t>(pf_i);
                const double pf_low = pf_lowEnd(pf_j, pf_a), pf_high = pf_highEnd(pf_j, pf_a);
                const double pf_lowTerm = pf_isOpen(pf_low) ? 0.0 : pf_a * pf_low;
                const double pf_highTerm = pf_isOpen(pf_high) ? 0.0 : pf_a * pf_high;
                const bool pf_ownLowIn = !pf_isOpen(pf_low) && std::isfinite(pf_lowTerm);
                const bool pf_ownHighIn = !pf_isOpen(pf_high) && std::isfinite(pf_highTerm);
                // a x_j <= U - (the others' smallest sum): the row's low sum with the column's own low end taken out
                if (!pf_isOpen(pf_rowUpper[pf_i]) && pf_openLow[pf_r] - (pf_ownLowIn ? 0 : 1) == 0)
                {
                    const double pf_others = pf_ownLowIn ? pf_down(pf_sumLow[pf_r] - pf_up(pf_lowTerm)) : pf_sumLow[pf_r];
                    const double pf_end = pf_up(pf_rowUpper[pf_i] - pf_others);
                    const double pf_bound = (pf_a > 0.0) ? pf_up(pf_end / pf_a) : pf_down(pf_end / pf_a);
                    if (std::isfinite(pf_bound))
                    {
                        if (pf_a > 0.0) { if (pf_bound < pf_newUpper) { pf_newUpper = pf_bound; pf_upperFrom = pf_i; pf_upperFromLowSum = true; } }
                        else if (pf_bound > pf_newLower) { pf_newLower = pf_bound; pf_lowerFrom = pf_i; pf_lowerFromLowSum = true; }
                    }
                }
                // a x_j >= L - (the others' largest sum)
                if (!pf_isOpen(pf_rowLower[pf_i]) && pf_openHigh[pf_r] - (pf_ownHighIn ? 0 : 1) == 0)
                {
                    const double pf_others = pf_ownHighIn ? pf_up(pf_sumHigh[pf_r] - pf_down(pf_highTerm)) : pf_sumHigh[pf_r];
                    const double pf_end = pf_down(pf_rowLower[pf_i] - pf_others);
                    const double pf_bound = (pf_a > 0.0) ? pf_down(pf_end / pf_a) : pf_up(pf_end / pf_a);
                    if (std::isfinite(pf_bound))
                    {
                        if (pf_a > 0.0) { if (pf_bound > pf_newLower) { pf_newLower = pf_bound; pf_lowerFrom = pf_i; pf_lowerFromLowSum = false; } }
                        else if (pf_bound < pf_newUpper) { pf_newUpper = pf_bound; pf_upperFrom = pf_i; pf_upperFromLowSum = false; }
                    }
                }
            }
            // a bound is only ever tightened, and an end still beyond 1e20 in magnitude stays no bound; its tags are the
            // row's that gave it and the tags of the bounds that row's sum is formed from
            const auto pf_tagsOf = [&](std::vector<std::uint64_t>& pf_into, int pf_row, bool pf_fromLowSum)
            {
                std::fill(pf_into.begin(), pf_into.end(), 0U);
                const std::size_t pf_r = static_cast<std::size_t>(pf_row);
                const std::vector<std::uint64_t>& pf_sums = pf_fromLowSum ? pf_rowLowTags : pf_rowHighTags;
                for (std::size_t pf_w = 0U; pf_w < pf_words; pf_w++) pf_into[pf_w] = pf_sums[pf_r * pf_words + pf_w];
                const int pf_t = pf_rowTag[pf_row];
                if (pf_t >= 0 && pf_t < pf_tags) pf_into[static_cast<std::size_t>(pf_t) / 64U] |= (std::uint64_t(1) << (static_cast<unsigned>(pf_t) % 64U));
            };
            if (pf_newLower > pf_lower[pf_j] && !pf_isOpen(pf_newLower))
            {
                if (pf_tagged) pf_tagsOf(pf_newLowerTags, pf_lowerFrom, pf_lowerFromLowSum);
                pf_lower[pf_j] = pf_newLower;
                pf_tightened = true;
                if (pf_tagged)
                    for (std::size_t pf_w = 0U; pf_w < pf_words; pf_w++) (*pf_lowerTags)[static_cast<std::size_t>(pf_j) * pf_words + pf_w] = pf_newLowerTags[pf_w];
            }
            if (pf_newUpper < pf_upper[pf_j] && !pf_isOpen(pf_newUpper))
            {
                if (pf_tagged) pf_tagsOf(pf_newUpperTags, pf_upperFrom, pf_upperFromLowSum);
                pf_upper[pf_j] = pf_newUpper;
                pf_tightened = true;
                if (pf_tagged)
                    for (std::size_t pf_w = 0U; pf_w < pf_words; pf_w++) (*pf_upperTags)[static_cast<std::size_t>(pf_j) * pf_words + pf_w] = pf_newUpperTags[pf_w];
            }
        }
        if (!pf_tightened) break;
        pf_tightening++;
    }
    return pf_tightening;
}

#endif
