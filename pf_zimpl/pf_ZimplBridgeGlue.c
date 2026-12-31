//*****************************************
//  Copyright (c) 2026 by Stan Stringfellow
//  SPDX-License-Identifier: LGPL-3.0-or-later
//*****************************************

/*
 * pf_ZimplBridgeGlue.c -- the symbols the Zimpl archive needs, owned here.
 *
 * MIXED PROVENANCE.  This file is PlasticFog code EXCEPT for the clearly
 * delimited block near the end, which is transcribed verbatim from upstream
 * zimpllib.c and stays under the GNU Lesser General Public License v3.  The
 * upstream header for that code is reproduced immediately above it, and the
 * exact inventory is in docs/design/pf_zimpl_compiler.md.
 *
 * WHY THIS FILE EXISTS.  libzimpl-pic.a needs exactly three symbols from
 * zimpllib.c.o -- "verbose" (7 members), "zpl_exit" (9 members) and
 * "zpl_var_print" (entry.c.o) -- and pulls that object in only if something
 * references one of them.  Defining all three here keeps zimpllib.c.o out of
 * the link entirely, which is decision D2 of the in-process survey:
 *
 *   - upstream zpl_exit() calls exit() (NDEBUG) or abort() unless a setjmp
 *     from zpl_read*() is live.  Every Zimpl error -- syntax, missing file,
 *     bad index -- goes through it.  A bridge that replicates main()'s flow,
 *     which is what byte-identical output requires (the Prog* is unreachable
 *     through zpl_read*, so the MPS comment header cannot be reproduced),
 *     therefore has to supply its own or terminate the service process on the
 *     first malformed model.
 *   - zpl_add_parameter() is transcribed rather than left to the archive
 *     because it lives in zimpllib.c too, and the facade supports defines.
 *
 * Per survey D6 the GMP allocator override is simply never installed: the
 * bridge passes with_management = false to numb_init(), following SCIP rather
 * than the CLI, so mp_set_memory_functions() is never called in a process that
 * may have other GMP tenants.  That decision is enacted in pf_ZimplBridge.cpp;
 * it is recorded here because this file is where a future maintainer will look
 * for "what did we take over from zimpllib.c".
 *
 * This file is ASCII with LF endings.
 */

#include <setjmp.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>
#include <stdbool.h>
#include <assert.h>

#include "zimpl/lint.h"
#include "zimpl/attribute.h"
#include "zimpl/mshell.h"

#include "zimpl/ratlptypes.h"
#include "zimpl/numb.h"
#include "zimpl/elem.h"
#include "zimpl/tuple.h"
#include "zimpl/mme.h"
#include "zimpl/set.h"
#include "zimpl/symbol.h"
#include "zimpl/define.h"
#include "zimpl/bound.h"
#include "zimpl/mono.h"
#include "zimpl/term.h"
#include "zimpl/stmt.h"
#include "zimpl/local.h"
#include "zimpl/list.h"
#include "zimpl/entry.h"
#include "zimpl/conname.h"
#include "zimpl/xlpglue.h"
#include "zimpl/prog.h"
#include "zimpl/strstore.h"
#include "zimpl/zimpllib.h"

#include "pf_ZimplBridgeGlue.h"

/* The process-global verbosity.  Upstream declares it in mme.h and defines it
 * in zimpllib.c; the definition is ours.  VERB_QUIET is upstream's library
 * default (zimpllib.c:70) and the only value that keeps Zimpl off stdout --
 * every verbose-gated statement in the tree writes to stdout or stderr, never
 * into a product file (survey S5).
 */
int verbose = VERB_QUIET;

static jmp_buf pf_zimpl_env;
static bool    pf_zimpl_jmp_ok = false;

/* zpl_exit -- the bridge's error return.
 *
 * Inside a compile this is a longjmp back to pf_ZimplGlue_protect(), which is
 * the whole point: the caller then runs the same teardown on the error path
 * that it runs on the success path, in upstream's order, and reports a failed
 * compile instead of dying.
 *
 * Outside a compile it is unreachable by construction.  Only code reached from
 * prog_load()/prog_execute() calls zpl_exit -- code.c, elem.c, inst.c, iread.c,
 * load.c, stmt.c, strstore2.c, vinst.c and the generated scanner -- and both
 * calls sit inside the protected region.  Nothing on the bridge's setup, write
 * or teardown path calls it (verified over the pinned tree).  If it happens
 * anyway that is a bridge defect, not a model error, so it aborts loudly rather
 * than pretending the compile failed: the alternative is returning from a
 * function upstream declares is_NORETURN.
 */
void zpl_exit(int retval)
{
   if (pf_zimpl_jmp_ok)
      longjmp(pf_zimpl_env, retval);

   fprintf(stderr,
      "*** pf_ZimplBridge: zpl_exit(%d) outside a compile region -- aborting\n",
      retval);
   fflush(stderr);

   abort();
}

int pf_ZimplGlue_protect(void (*body)(void* arg), void* arg)
{
   assert(body != NULL);
   assert(!pf_zimpl_jmp_ok);

   int const rc = setjmp(pf_zimpl_env);

   if (rc == 0)
   {
      pf_zimpl_jmp_ok = true;

      (*body)(arg);
   }
   pf_zimpl_jmp_ok = false;

   return rc;
}

void pf_ZimplGlue_setVerbose(int level)
{
   verbose = level;
}

int pf_ZimplGlue_getVerbose(void)
{
   return verbose;
}

void pf_ZimplGlue_connameReset(int useFullForm)
{
   /* CON_FORM_MAKE makes conname_set() return at its early exit, before it can
    * reach xlp_conname_exists(prog_get_lp(), ...).  That matters: prog.c's
    * lp_data is set only by prog_execute(), so at the top of a compile it is
    * either NULL or a dangling pointer to the previous compile's freed Lps.
    */
   conname_format(CON_FORM_MAKE);

   /* The set/free pair.  After a failed compile this overwrites -- and thereby
    * orphans, bounded by one pair per failure -- the cname/cpfix a skipped
    * inst.c conname_free() left behind, and then frees its own allocation, so
    * the compile that follows starts with cname == NULL.  See the hazard note
    * in pf_ZimplBridgeGlue.h.
    */
   (void)conname_set("");
   conname_free();

   /* Explicit on every compile, never inherited: survey S8. */
   conname_format(useFullForm != 0 ? CON_FORM_FULL : CON_FORM_NAME);
}

void pf_ZimplGlue_freeZimplBuffer(char* buffer)
{
   if (buffer != NULL)
      free(buffer);   /* mshell's free, see the header note */
}

unsigned long pf_ZimplGlue_memUsed(void)
{
#if defined(NO_MSHELL)
   return 0UL;
#else
   return (unsigned long)mem_used();
#endif
}

/* ------------------------------------------------------------------------- *
 * BEGIN TRANSCRIPTION FROM UPSTREAM zimpllib.c  (LGPL v3, see header below)
 *
 * is_valid_identifier() (zimpllib.c:112-127), zpl_var_print() (:129-159) and
 * zpl_add_parameter() (:161-211) of the pinned commit
 * c3f9d4debe2d806ed98c6204b24744d1ab3be2f8, reproduced without modification so
 * that zimpllib.c.o is not linked.  Do not "improve" this code: its behaviour
 * is part of the parity contract.
 * ------------------------------------------------------------------------- */

/* * * * * * * * * * * * * * * * * * * * * * * * * * * * * * * * * * * * * * */
/*                                                                           */
/*   File....: zimpllib.c                                                    */
/*   Name....: ZIMPL Library Interface                                       */
/*   Author..: Thorsten Koch                                                 */
/*   Copyright by Author, All rights reserved                                */
/*                                                                           */
/* * * * * * * * * * * * * * * * * * * * * * * * * * * * * * * * * * * * * * */
/*
 * Copyright (C) 2005-2026 by Thorsten Koch <koch@zib.de>
 *
 * This program is free software; you can redistribute it and/or
 * modify it under the terms of the GNU Lesser General Public License
 * as published by the Free Software Foundation; either version 3
 * of the License, or (at your option) any later version.
 *
 * This program is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 * GNU Lesser General Public License for more details.
 *
 * You should have received a copy of the GNU Lesser General Public License
 * along with this program; if not, write to the Free Software
 * Foundation, Inc., 51 Franklin St, Fifth Floor, Boston, MA 02110-1301, USA.
 */

static bool is_valid_identifier(char const* s)
{
   assert(s != NULL);

   /* Identifiers start with a letter or a '_'
    */
   if (!isalpha(*s) && *s != '_')
      return false;

   /* Then letters, digits or '_' can follow.
    */
   while(isalnum(*++s) || *s == '_')
      ;

   return *s == '\0';
}

void zpl_var_print(FILE* fp, Var const* var)
{
   char const* name  = xlp_getvarname(prog_get_lp(), var);
   VarClass    class = xlp_getclass(prog_get_lp(), var);
   Bound*      lower = xlp_getlower(prog_get_lp(), var);
   Bound*      upper = xlp_getupper(prog_get_lp(), var);

   fprintf(fp, "\"%s\" ", name);

   switch(class)
   {
   case VAR_CON :
      fprintf(fp, "real [");
      break;
   case VAR_IMP :
      fprintf(fp, "implicit integer [");
      break;
   case VAR_INT :
      fprintf(fp, "integer [");
      break;
   default :
      abort();
   }
   bound_print(fp, lower);
   fprintf(fp, ",");
   bound_print(fp, upper);
   fprintf(fp, "] ");

   bound_free(upper);
   bound_free(lower);
}

void zpl_add_parameter(char const* def)
{
   char const* warning =
      "--- Warning 175: Illegal syntax for command line define \"%s\" -- ignored\n";
   Set*    set;
   Symbol* sym;
   Tuple*  tuple;
   Entry*  entry;
   char*   name;
   char*   value;

   assert(def != NULL);

   name  = strdup(def);
   value = strchr(name, '=');

   if (value == NULL)
   {
      fprintf(stderr, warning, def);
      free(name);
      return;
   }
   *value = '\0';
   value++;

   if (strlen(name) == 0 || strlen(value) == 0 || !is_valid_identifier(name))
   {
      if (verbose > VERB_QUIET)
         fprintf(stderr, warning, def);
      free(name);
      return;
   }
   set   = set_pseudo_new();
   sym   = symbol_new(str_new(name), SYM_ERR, set, 1, ENTRY_NULL);
   tuple = tuple_new(0);

   if (!numb_is_number(value))
      entry = entry_new_strg(tuple, str_new(value));
   else
   {
      Numb* numb  = numb_new_ascii(value);
      entry       = entry_new_numb(tuple, numb);

      numb_free(numb);
   }
   symbol_add_entry(sym, entry);

   tuple_free(tuple);
   set_free(set);
   free(name);
}

/* ------------------------------------------------------------------------- *
 * END TRANSCRIPTION FROM UPSTREAM zimpllib.c
 * ------------------------------------------------------------------------- */
