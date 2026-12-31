//*****************************************
//  Copyright (c) 2026 by Stan Stringfellow
//  SPDX-License-Identifier: EPL-2.0
//*****************************************

/*
 * pf_ZimplBridgeGlue.h -- the C-linkage surface of the Zimpl bridge glue.
 *
 * The three symbols the Zimpl archive needs from zimpllib.c ("verbose",
 * "zpl_exit", "zpl_var_print"), plus "zpl_add_parameter" for -D support, are
 * defined in pf_ZimplBridgeGlue.c so that zimpllib.c.o is never pulled out of
 * libzimpl-pic.a.  That is decision D2 of docs/design/zimpl_inprocess_survey.md:
 * upstream's zpl_exit() calls exit()/abort() whenever no setjmp from zpl_read*
 * is live, which would take a service process down on the first malformed
 * model.  Owning zpl_exit is what makes a caught error path possible.
 *
 * This header declares only the fresh PlasticFog helpers.  The Zimpl symbols
 * themselves are declared by the vendor headers (zimpl/mme.h, zimpl/zimpllib.h)
 * and are deliberately not restated here.
 */

#ifndef PF_ZIMPL_BRIDGE_GLUE_H
#define PF_ZIMPL_BRIDGE_GLUE_H

#ifdef __cplusplus
extern "C" {
#endif

/*
 * Run body(arg) inside the bridge's setjmp region.
 *
 * Returns 0 if body() returned normally, otherwise the value zpl_exit() is
 * called with (a longjmp of 0 is reported as 1, per C semantics).  The region
 * is closed before the call returns, so a later zpl_exit() -- which cannot
 * happen by construction, see pf_ZimplBridgeGlue.c -- does not jump into a
 * dead frame.
 *
 * body() must keep to trivially destructible automatic objects: a longjmp out
 * of it runs no C++ destructors.
 */
extern int pf_ZimplGlue_protect(void (*body)(void* arg), void* arg);

/* Set the process-global Zimpl verbosity.  VERB_QUIET (0) keeps Zimpl off
 * stdout entirely; the bridge sets it on every compile because upstream never
 * resets it (survey S6). */
extern void pf_ZimplGlue_setVerbose(int level);

/* Current value of the process-global Zimpl verbosity. */
extern int pf_ZimplGlue_getVerbose(void);

/*
 * Constraint-name hygiene, run before every compile.
 *
 * Two upstream facts, both from survey S2/S8:
 *
 *   1. conname.c's statics are reset by no *_exit.  A longjmp out of a subto
 *      skips inst.c's conname_free(), leaving "cname" non-NULL, which makes the
 *      NEXT compile trip assert(cname == NULL) in conname_set().
 *   2. "cform" is likewise never reset, so a compile that does not set it
 *      explicitly inherits the previous compile's constraint-name format.
 *
 * This routine corrects both through the public API only: it forces a format that
 * cannot reach xlp_conname_exists() (CON_FORM_MAKE returns early in
 * conname_set), performs one conname_set/conname_free pair -- the same pairing
 * inst.c uses, and the only safe way to call conname_free, which asserts
 * cname != NULL -- and then installs the requested format explicitly.
 *
 * useFullForm != 0 selects CON_FORM_FULL ("-n cf"), 0 selects CON_FORM_NAME,
 * which is upstream's default and what the subproblem compile uses.
 *
 * HAZARD, for anyone who rebuilds the vendor library without NDEBUG: the
 * conname_set() in here trips assert(cname == NULL) exactly when it is doing
 * its job, i.e. after a failed compile left the static populated.  The
 * installed archive is a Release (NDEBUG) build, so the assertion is compiled
 * out and the call cleanly overwrites the orphaned pointers.  There is no
 * public API that can free them instead: conname.c exposes no reset, and
 * calling conname_free() blindly would double-free "cpfix", which conname_free
 * frees without nulling.  See docs/design/pf_zimpl_compiler.md.
 */
extern void pf_ZimplGlue_connameReset(int useFullForm);

/*
 * Free a buffer that Zimpl allocated -- in practice the prog_tostr() result.
 *
 * This is not a convenience.  The vendor CMake build does not define
 * NO_MSHELL, so libzimpl-pic.a carries the TRACKING mshell: every allocation
 * is prefixed with an MHDR header and carries tags, and malloc/free are macros
 * that redirect to mem_malloc/mem_free wherever zimpl/mshell.h is in scope.
 * Calling plain free() on a Zimpl-allocated pointer would hand libc an
 * interior pointer.  pf_ZimplBridge.cpp deliberately does not include
 * mshell.h -- it would rewrite malloc/free for the C++ standard library too --
 * so it releases such buffers through here instead.
 */
extern void pf_ZimplGlue_freeZimplBuffer(char* buffer);

/* Bytes currently held by Zimpl's mshell accounting.  Evidence for the
 * bounded-leak claim in the repeat-compile test; 0 if the vendor library is
 * built with NO_MSHELL. */
extern unsigned long pf_ZimplGlue_memUsed(void);

#ifdef __cplusplus
}
#endif

#endif /* PF_ZIMPL_BRIDGE_GLUE_H */
