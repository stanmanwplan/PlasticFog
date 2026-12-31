//*****************************************
//  Copyright (c) 2026 by Stan Stringfellow
//  SPDX-License-Identifier: EPL-2.0
//*****************************************
//
//  pf_ZimplModelText -- what a Zimpl model's TEXT says each of its symbols and
//  each of its numbers is read for, before any value is looked at.
//
//  The model is split into statements exactly as Zimpl's own loader splits it
//  (load.c: a control character reads as a blank, a '#' outside a string runs
//  through the end of its line, a ';' outside a string ends the statement,
//  leading blanks are dropped, a statement without its ';' at the end of a file
//  is ignored, and `include "<file>";` is replaced by that file's statements),
//  so the statements can be handed back to Zimpl one by one.  A statement's
//  tokens are Zimpl's scanner's (mmlscan.l): its reserved words in every
//  spelling it gives one (`modulo` is `mod`; `|` is `with`, `:` is `do`, `\` is
//  `without` and `^` is `**`, which reach the reading as operators), and a
//  string between double quotes or between single ones.  Every token of a
//  statement that can carry a value -- a reference to a declared parameter or
//  set, or a number written in the text -- is given the role of its position:
//
//    Structural  a set definition, a defset/defnumb/defstrg/defbool, an index
//                set ('[...]' of a declaration, a subscript, a tuple '<...>',
//                a '{...}' set expression), a `with` filter, an `if` (its
//                condition and its branches), a `forall`/`sum`/`prod`/`min`/
//                `max` range, a `do check`, an sos, a `vif` or `vabs`, a set or
//                string function (card, ord, ...): a change there can change
//                which rows, columns or entries exist.
//    Cost        a summand of an objective (with a variable: its coefficient;
//                without one: the objective's constant).
//    Bound       a variable declaration's lower or upper bound.
//    Side        a summand of a constraint that holds no variable: it moves to
//                the constraint's side.
//    Coefficient a summand of a constraint that holds a variable: an entry of
//                the matrix.
//    Other       a variable's priority or start value.
//
//  Everything a set definition reads is Structural.  A parameter's own
//  definition gives the parameters it reads no role (its index set aside): the
//  defined parameter's values are compared on their own, and take the roles of
//  the positions that read it.  A `do print` reads without effect on the model.
//  The reading is conservative: a position it cannot place is Structural,
//  never one of the value roles.
//
#pragma once

#include <map>
#include <set>
#include <string>
#include <vector>

namespace pf_ZimplModelText
{
    enum Role : unsigned
    {
        RoleNone        = 0,
        RoleStructural  = 1u << 0,
        RoleCost        = 1u << 1,
        RoleBound       = 1u << 2,
        RoleSide        = 1u << 3,
        RoleCoefficient = 1u << 4,
        RoleOther       = 1u << 5,
    };

    /// The value roles a data change may hold and still be applied in place.
    const unsigned kValueRoles = RoleCost | RoleBound | RoleSide;

    /// The roles, as words joined by '+', in the order of the enum; "none" for 0.
    std::string roleWords(unsigned roles);

    /// The words Zimpl's scanner reserves, each in every spelling the scanner gives it (mmlscan.l): none is the name
    /// of a parameter, a set or a variable.
    const std::set<std::string>& reservedWords();

    /// One token of a statement.
    struct Token
    {
        enum Kind { Name, Number, String, Op } kind = Op;
        std::string text;
        unsigned    role = RoleNone;   ///< for a Name of a parameter or set, or a Number
    };

    /// One statement as the loader hands it to the parser.
    struct Statement
    {
        std::string           kind;       ///< set, param, var, minimize, maximize, subto, defnumb, defstrg, defbool, defset, do, sos
        std::string           name;       ///< the declared name; empty for `do`
        std::string           fileName;   ///< the file it came from, as the loader names it
        std::string           text;       ///< the statement as the loader keeps it, ending in ';'
        std::vector<Token>    tokens;
        std::set<std::string> varsRead;   ///< the declared variables it names
    };

    /// What the text says.
    struct Analysis
    {
        bool                                          ok = false;
        std::string                                   error;        ///< why the text could not be read whole
        std::vector<Statement>                        statements;   ///< program order, includes resolved
        std::set<std::string>                         variables;    ///< declared variable names
        std::set<std::string>                         parameters;   ///< declared parameter names
        std::set<std::string>                         sets;         ///< declared set names
        std::map<std::string, unsigned>               roles;        ///< parameter or set -> the roles of every position that reads it
        std::map<std::string, std::set<size_t>>       readers;      ///< parameter or set -> the statements (by index) that give it a role
        std::string                                   refusal;      ///< non-empty: a construct whose values the reading does not follow
    };

    /**
     * Read the model whose entry file is \p entryFileName, its source files
     * given by logical name.  Fails (ok false, error set) on an include of a
     * file not given, an unterminated string, or a statement of no kind the
     * loader knows.
     */
    Analysis analyze(const std::string& entryFileName, const std::map<std::string, std::string>& sources);

    /// How two texts of one model differ.
    struct TextChange
    {
        bool             sameShape = false;   ///< same statements, kinds and names, in the same order
        std::string      structural;          ///< non-empty: why the change is not a value change
        unsigned         roles = RoleNone;    ///< the roles of the numbers that changed
        std::set<size_t> statements;          ///< the statements (by index) whose text changed
    };

    /**
     * Compare two texts of one model.  A set or param statement may change in
     * any way (its values are compared on their own).  Any other statement may
     * change only in numbers written at a Cost, Bound or Side position; a
     * changed name, string, operator or token count, or a changed number at
     * any other position, is a structural change.
     */
    TextChange compare(const Analysis& before, const Analysis& after);

    /// The loader's statement kind as Zimpl's StmtType value (stmt.h), or 0.
    int statementType(const std::string& kind);
}
