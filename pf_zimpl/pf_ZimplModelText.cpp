//*****************************************
//  Copyright (c) 2026 by Stan Stringfellow
//  SPDX-License-Identifier: EPL-2.0
//*****************************************
//
//  pf_ZimplModelText -- see the header.

#include "pf_ZimplModelText.h"

#include <cctype>
#include <cstdio>
#include <functional>

namespace pf_ZimplModelText
{
namespace
{
    // The loader's statement kinds (load.c add_stmt) and their StmtType values (stmt.h).
    struct KindEntry
    {
        const char* word;
        int         type;
    };
    const KindEntry kKinds[] = {{"set", 1},     {"param", 2},   {"var", 3},     {"minimize", 4},
                                {"maximize", 5}, {"subto", 6},  {"defnumb", 7}, {"defstrg", 7},
                                {"defbool", 7},  {"defset", 7}, {"do", 8},      {"sos", 9}};

    // Words whose values the reading does not follow: a random draw depends on how many draws came before it, and the
    // rest make Zimpl add rows, columns or terms of its own.
    const char* const kRefusedWords[] = {"random", "vif", "vabs", "indicator", "qubo", "penalty1", "penalty2",
                                         "penalty3", "penalty4", "penalty5", "penalty6", "penalty7", "penalty8"};

    // load.c get_line and skip_comment, one statement at a time: a control character reads as a blank, a newline in a
    // string is an error, leading blanks are dropped, a '#' outside a string runs through its line's newline, and a
    // ';' outside a string ends the statement.  What is left at the end of the file is ignored (Zimpl warns 162).
    bool splitFile(const std::string& bytes, std::vector<std::string>& out, std::string& error)
    {
        std::string cur;
        bool inString = false;
        size_t i = 0;
        for (;;)
        {
            if (i >= bytes.size())
            {
                if (inString)
                {
                    error = "an unterminated string";
                    return false;
                }
                return true;
            }
            int c = static_cast<unsigned char>(bytes[i++]);
            if (inString && c == '\n')
            {
                error = "an unterminated string";
                return false;
            }
            if (c == '\n') c = ' ';
            if (std::iscntrl(c)) c = ' ';
            if (cur.empty() && std::isspace(c)) continue;
            if (c == '"') inString = !inString;
            if (!inString && c == '#')
            {
                while (i < bytes.size() && bytes[i] != '\n')
                    ++i;
                if (i < bytes.size()) ++i;
                continue;
            }
            cur.push_back(static_cast<char>(c));
            if (!inString && c == ';')
            {
                out.push_back(cur);
                cur.clear();
            }
        }
    }

    std::vector<Token> tokenize(const std::string& s)
    {
        std::vector<Token> out;
        size_t i = 0;
        while (i < s.size())
        {
            const unsigned char c = static_cast<unsigned char>(s[i]);
            if (std::isspace(c))
            {
                ++i;
                continue;
            }
            Token tok;
            if (c == '"' || c == '\'')
            {
                // a string stands between double quotes or between single ones (mmlscan.l), whatever it holds
                size_t j = s.find(static_cast<char>(c), i + 1);
                if (j == std::string::npos) j = s.size() - 1;
                tok.kind = Token::String;
                tok.text = s.substr(i, j - i + 1);
                i = j + 1;
            }
            else if (std::isalpha(c) || c == '_')
            {
                size_t j = i + 1;
                while (j < s.size() && (std::isalnum(static_cast<unsigned char>(s[j])) || s[j] == '_')) ++j;
                tok.kind = Token::Name;
                tok.text = s.substr(i, j - i);
                i = j;
            }
            else if (std::isdigit(c) || (c == '.' && i + 1 < s.size() && std::isdigit(static_cast<unsigned char>(s[i + 1]))))
            {
                size_t j = i;
                while (j < s.size() && std::isdigit(static_cast<unsigned char>(s[j]))) ++j;
                if (j < s.size() && s[j] == '.' && j + 1 < s.size() && std::isdigit(static_cast<unsigned char>(s[j + 1])))
                {
                    ++j;
                    while (j < s.size() && std::isdigit(static_cast<unsigned char>(s[j]))) ++j;
                }
                if (j < s.size() && (s[j] == 'e' || s[j] == 'E'))
                {
                    size_t k = j + 1;
                    if (k < s.size() && (s[k] == '+' || s[k] == '-')) ++k;
                    if (k < s.size() && std::isdigit(static_cast<unsigned char>(s[k])))
                    {
                        j = k;
                        while (j < s.size() && std::isdigit(static_cast<unsigned char>(s[j]))) ++j;
                    }
                }
                tok.kind = Token::Number;
                tok.text = s.substr(i, j - i);
                i = j;
            }
            else
            {
                static const char* const two[] = {":=", "<=", ">=", "==", "!=", "**", ".."};
                tok.kind = Token::Op;
                tok.text = std::string(1, static_cast<char>(c));
                for (const char* w : two)
                {
                    if (s.compare(i, 2, w) == 0)
                    {
                        tok.text = w;
                        break;
                    }
                }
                i += tok.text.size();
            }
            out.push_back(tok);
        }
        return out;
    }

    // A reserved word is not the end of an operand, so a sign after it begins an operand and does not join two
    // summands -- but `infinity`, which is a value.
    bool isKeyword(const std::string& w)
    {
        return w != "infinity" && reservedWords().count(w) != 0;
    }

    bool isOperandEnd(const Token& t)
    {
        if (t.kind == Token::Name) return !isKeyword(t.text);
        if (t.kind == Token::Number || t.kind == Token::String) return true;
        return t.text == ")" || t.text == "]" || t.text == "}" || t.text == ">" || t.text == "!";
    }

    bool isOpen(const Token& t)  { return t.kind == Token::Op && (t.text == "(" || t.text == "[" || t.text == "{"); }
    bool isClose(const Token& t) { return t.kind == Token::Op && (t.text == ")" || t.text == "]" || t.text == "}"); }

    bool isRangeKeyword(const std::string& w)
    {
        return w == "sum" || w == "prod" || w == "forall" || w == "exists" || w == "min" || w == "max" ||
               w == "argmin" || w == "argmax";
    }

    bool isSetFunction(const std::string& w)
    {
        return w == "card" || w == "ord" || w == "proj" || w == "permute" || w == "powerset" || w == "subsets" ||
               w == "indexset" || w == "length" || w == "substr" || w == "match" || w == "vabs" || w == "random";
    }

    // The roles of one statement's tokens.
    struct Reader
    {
        std::vector<Token>& t;
        Analysis&           a;
        size_t              statementIndex;

        void mark(size_t i, unsigned role)
        {
            Token& x = t[i];
            if (x.kind == Token::Number)
            {
                x.role |= role;
                return;
            }
            if (x.kind != Token::Name) return;
            if (a.parameters.count(x.text) == 0 && a.sets.count(x.text) == 0) return;
            x.role |= role;
            a.roles[x.text] |= role;
            a.readers[x.text].insert(statementIndex);
        }

        void all(size_t b, size_t e, unsigned role)
        {
            for (size_t i = b; i < e && i < t.size(); ++i) mark(i, role);
        }

        // one past the bracket matching the opener at i
        size_t close(size_t i, size_t e) const
        {
            int depth = 0;
            for (size_t k = i; k < e; ++k)
            {
                if (isOpen(t[k])) ++depth;
                else if (isClose(t[k]) && --depth == 0) return k + 1;
            }
            return e;
        }

        // one past the `end` of the `if` or `vif` at i
        size_t closeIf(size_t i, size_t e) const
        {
            int depth = 0;
            for (size_t k = i; k < e; ++k)
            {
                if (t[k].kind != Token::Name) continue;
                if (t[k].text == "if" || t[k].text == "vif") ++depth;
                else if (t[k].text == "end" && --depth == 0) return k + 1;
            }
            return e;
        }

        // one past the `>` closing the tuple opened at i
        size_t closeTuple(size_t i, size_t e) const
        {
            int depth = 0;
            for (size_t k = i + 1; k < e; ++k)
            {
                if (isOpen(t[k])) ++depth;
                else if (isClose(t[k])) --depth;
                else if (depth == 0 && t[k].kind == Token::Op && t[k].text == ">") return k + 1;
            }
            return e;
        }

        // one past the `do` or `:` that ends the range opened by the keyword at i
        size_t closeRange(size_t i, size_t e) const
        {
            int depth = 0;
            for (size_t k = i + 1; k < e; ++k)
            {
                const Token& x = t[k];
                if (isOpen(x)) ++depth;
                else if (isClose(x)) --depth;
                else if (depth == 0 && ((x.kind == Token::Name && x.text == "do") || (x.kind == Token::Op && x.text == ":")))
                    return k + 1;
                else if (x.kind == Token::Name && (x.text == "if" || x.text == "vif"))
                    k = closeIf(k, e) - 1;
            }
            return e;
        }

        // The structural region that starts at i, if one does: its end; i where none starts.
        size_t structuralAt(size_t i, size_t e, const Token* prev) const
        {
            const Token& x = t[i];
            if (x.kind == Token::Op && (x.text == "[" || x.text == "{")) return close(i, e);
            if (x.kind == Token::Op && x.text == "<" && (prev == nullptr || !isOperandEnd(*prev))) return closeTuple(i, e);
            if (x.kind == Token::Name && (x.text == "if" || x.text == "vif")) return closeIf(i, e);
            if (x.kind == Token::Name && isSetFunction(x.text) && i + 1 < e && t[i + 1].text == "(") return close(i + 1, e);
            if (x.kind == Token::Name && isRangeKeyword(x.text) && i + 1 < e && t[i + 1].text != "(") return closeRange(i, e);
            return i;
        }

        // Each summand of [b, e): a structural region inside it is Structural; the rest takes varRole when the summand
        // holds a variable and constRole when it holds none.
        void summands(size_t b, size_t e, unsigned varRole, unsigned constRole)
        {
            size_t start = b;
            int depth = 0;
            const Token* prev = nullptr;
            for (size_t i = b; i <= e; ++i)
            {
                bool split = (i == e);
                if (!split)
                {
                    const Token& x = t[i];
                    if (depth == 0)
                    {
                        const size_t s = structuralAt(i, e, prev);
                        if (s != i)
                        {
                            prev = &t[s - 1];
                            i = s - 1;
                            continue;
                        }
                    }
                    if (isOpen(x)) ++depth;
                    else if (isClose(x)) --depth;
                    else if (depth == 0 && x.kind == Token::Op && (x.text == "+" || x.text == "-") && prev != nullptr &&
                             isOperandEnd(*prev))
                        split = true;
                    if (!split) prev = &x;
                }
                if (!split) continue;
                summand(start, i, varRole, constRole);
                start = i + 1;
                prev = nullptr;
            }
        }

        void summand(size_t b, size_t e, unsigned varRole, unsigned constRole)
        {
            bool hasVar = false;
            for (size_t i = b; i < e; ++i)
                if (t[i].kind == Token::Name && a.variables.count(t[i].text)) hasVar = true;
            const unsigned role = hasVar ? varRole : constRole;
            const Token* prev = nullptr;
            for (size_t i = b; i < e; ++i)
            {
                const size_t s = structuralAt(i, e, prev);
                if (s != i)
                {
                    all(i, s, RoleStructural);
                    prev = &t[s - 1];
                    i = s - 1;
                    continue;
                }
                mark(i, role);
                prev = &t[i];
            }
        }

        // A constraint list: forall ranges, if blocks, `and`, and constraints of two or three sides.
        void constraintList(size_t b, size_t e)
        {
            size_t i = b;
            while (i < e)
            {
                if (t[i].kind == Token::Name && t[i].text == "forall")
                {
                    const size_t r = closeRange(i, e);
                    all(i, r, RoleStructural);
                    i = r;
                    continue;
                }
                if (t[i].kind == Token::Name && (t[i].text == "if" || t[i].text == "vif"))
                {
                    const size_t r = closeIf(i, e);
                    all(i, r, RoleStructural);
                    i = r;
                    if (i < e && t[i].kind == Token::Name && t[i].text == "and") ++i;
                    continue;
                }
                // one constraint: up to a top-level `and` or the end
                size_t j = i;
                int depth = 0;
                const Token* prev = nullptr;
                std::vector<size_t> cuts;
                for (; j < e; ++j)
                {
                    if (depth == 0)
                    {
                        const size_t s = structuralAt(j, e, prev);
                        if (s != j)
                        {
                            prev = &t[s - 1];
                            j = s - 1;
                            continue;
                        }
                    }
                    const Token& x = t[j];
                    if (isOpen(x)) ++depth;
                    else if (isClose(x)) --depth;
                    else if (depth == 0 && x.kind == Token::Op && (x.text == "<=" || x.text == ">=" || x.text == "=="))
                        cuts.push_back(j);
                    else if (depth == 0 && x.kind == Token::Name && x.text == "and")
                        break;
                    prev = &x;
                }
                size_t from = i;
                for (size_t c : cuts)
                {
                    summands(from, c, RoleCoefficient, RoleSide);
                    from = c + 1;
                }
                summands(from, j, RoleCoefficient, RoleSide);
                i = (j < e) ? j + 1 : e;
            }
        }
    };

    std::string directoryOf(const std::string& file)
    {
        const size_t slash = file.rfind('/');
        return slash == std::string::npos ? std::string() : file.substr(0, slash + 1);
    }
}

// Zimpl's reserved words, every spelling its scanner gives one (mmlscan.l: `modulo` is `mod`). The scanner's other
// second spellings are not words and reach the reading as operators: `|` for `with`, `:` for `do`, `\` for
// `without`, `^` for `**`.
const std::set<std::string>& reservedWords()
{
    static const std::set<std::string> words = {
        "not", "and", "or", "xor", "set", "param", "var", "maximize", "minimize", "subto", "sos", "defnumb", "defstrg",
        "defbool", "defset", "in", "with", "do", "binary", "integer", "real", "sum", "prod", "forall", "exists", "vif",
        "if", "then", "else", "end", "to", "by", "union", "inter", "symdiff", "cross", "proj", "without", "mod",
        "modulo", "div", "min", "max", "argmin", "argmax", "read", "as", "skip", "use", "comment", "scale", "separate",
        "checkonly", "indicator", "qubo", "penalty1", "penalty2", "penalty3", "penalty4", "penalty5", "penalty6",
        "penalty7", "penalty8", "card", "abs", "vabs", "sgn", "round", "floor", "ceil", "log", "ln", "exp", "sqrt",
        "sin", "cos", "tan", "asin", "acos", "atan", "pow", "sgnpow", "priority", "startval", "default", "subsets",
        "powerset", "indexset", "permute", "print", "check", "infinity", "random", "ord", "type1", "type2", "implicit",
        "length", "substr", "match"};
    return words;
}

std::string roleWords(unsigned roles)
{
    static const char* const words[] = {"structural", "cost", "bound", "side", "coefficient", "other"};
    std::string out;
    for (unsigned i = 0; i < 6; ++i)
    {
        if ((roles & (1u << i)) == 0) continue;
        if (!out.empty()) out += "+";
        out += words[i];
    }
    return out.empty() ? "none" : out;
}

int statementType(const std::string& kind)
{
    for (const KindEntry& k : kKinds)
        if (kind == k.word) return k.type;
    return 0;
}

Analysis analyze(const std::string& entryFileName, const std::map<std::string, std::string>& sources)
{
    Analysis a;
    // ----- the loader's statements, includes resolved (load.c prog_load, make_pathname) ---------------------------
    std::function<bool(const std::string&, int)> load = [&](const std::string& file, int depth) -> bool
    {
        auto it = sources.find(file);
        if (it == sources.end()) it = sources.find(file + ".zpl");
        if (it == sources.end())
        {
            a.error = "the model reads the source '" + file + "', which is not among its source files";
            return false;
        }
        if (depth > 64)
        {
            a.error = "includes nest deeper than 64";
            return false;
        }
        std::vector<std::string> texts;
        std::string error;
        if (!splitFile(it->second, texts, error))
        {
            a.error = file + ": " + error;
            return false;
        }
        for (const std::string& s : texts)
        {
            char included[1024];
            if (std::sscanf(s.c_str(), "include \"%1023[^\"]\"", included) == 1)
            {
                const std::string name = included;
                if (!load(name[0] == '/' ? name : directoryOf(file) + name, depth + 1)) return false;
                continue;
            }
            Statement st;
            for (const KindEntry& k : kKinds)
            {
                const size_t n = std::char_traits<char>::length(k.word);
                if (s.compare(0, n, k.word) == 0 && s.size() > n && std::isspace(static_cast<unsigned char>(s[n])))
                {
                    st.kind = k.word;
                    break;
                }
            }
            if (st.kind.empty())
            {
                a.error = file + ": a statement of no kind the loader knows: " + s.substr(0, 60);
                return false;
            }
            st.fileName = file;
            st.text = s;
            a.statements.push_back(st);
        }
        return true;
    };
    if (!load(entryFileName, 0)) return a;

    // ----- the declarations first: a reference is to a name declared anywhere -------------------------------------
    for (Statement& st : a.statements)
    {
        st.tokens = tokenize(st.text);
        if (st.kind != "do" && st.tokens.size() > 1 && st.tokens[1].kind == Token::Name) st.name = st.tokens[1].text;
        if (st.kind == "var") a.variables.insert(st.name);
        else if (st.kind == "param") a.parameters.insert(st.name);
        else if (st.kind == "set") a.sets.insert(st.name);
        if (st.kind == "sos" && a.refusal.empty()) a.refusal = "the model declares a special ordered set";
        for (const Token& x : st.tokens)
        {
            if (x.kind != Token::Name || !a.refusal.empty()) continue;
            for (const char* w : kRefusedWords)
                if (x.text == w) a.refusal = std::string("the model uses `") + w + "`";
        }
    }
    for (Statement& st : a.statements)
        for (const Token& x : st.tokens)
            if (x.kind == Token::Name && a.variables.count(x.text)) st.varsRead.insert(x.text);

    // ----- the roles -------------------------------------------------------------------------------------------------
    for (size_t n = 0; n < a.statements.size(); ++n)
    {
        Statement& st = a.statements[n];
        std::vector<Token>& t = st.tokens;
        Reader r{t, a, n};
        const size_t e = t.size();
        if (st.kind == "defnumb" || st.kind == "defstrg" || st.kind == "defbool" || st.kind == "defset" ||
            st.kind == "sos")
        {
            r.all(2, e, RoleStructural);
            continue;
        }
        if (st.kind == "set")
        {
            // everything a set's definition reads decides which tuples exist
            r.all(2, e, RoleStructural);
            continue;
        }
        if (st.kind == "do")
        {
            bool check = false;
            for (const Token& x : t)
                if (x.kind == Token::Name && x.text == "check") check = true;
            if (check) r.all(1, e, RoleStructural);
            continue;
        }
        if (st.kind == "param")
        {
            // the index set is structural; the definition is the parameter's own value, compared on its own
            if (e > 2 && t[2].text == "[") r.all(2, r.close(2, e), RoleStructural);
            continue;
        }
        if (st.kind == "var")
        {
            size_t i = 2;
            if (i < e && t[i].text == "[")
            {
                const size_t c = r.close(i, e);
                r.all(i, c, RoleStructural);
                i = c;
            }
            // bounds, priority and start value, each up to the next of them at the top level
            unsigned role = RoleStructural;
            size_t from = i;
            int depth = 0;
            for (; i < e; ++i)
            {
                const Token& x = t[i];
                if (isOpen(x)) ++depth;
                else if (isClose(x)) --depth;
                else if (x.kind == Token::Name && (x.text == "if" || x.text == "vif"))
                {
                    i = r.closeIf(i, e) - 1;
                    continue;
                }
                if (depth != 0) continue;
                const bool lower = x.kind == Token::Op && x.text == ">=";
                const bool upper = x.kind == Token::Op && x.text == "<=";
                const bool other = x.kind == Token::Name && (x.text == "priority" || x.text == "startval");
                const bool last = x.kind == Token::Op && x.text == ";";
                if (lower || upper || other || last)
                {
                    if (i > from) r.summands(from, i, role, role);
                    role = (lower || upper) ? RoleBound : RoleOther;
                    from = i + 1;
                }
            }
            continue;
        }
        if (st.kind == "minimize" || st.kind == "maximize" || st.kind == "subto")
        {
            size_t i = 2;
            while (i < e && !(t[i].kind == Token::Op && t[i].text == ":") && !(t[i].kind == Token::Name && t[i].text == "do"))
                ++i;
            const size_t body = i + 1;
            const size_t end = (e > 0 && t[e - 1].text == ";") ? e - 1 : e;
            if (st.kind == "subto")
                r.constraintList(body, end);
            else
                r.summands(body, end, RoleCost, RoleCost);
            continue;
        }
    }
    a.ok = true;
    return a;
}

TextChange compare(const Analysis& before, const Analysis& after)
{
    TextChange c;
    if (!before.ok || !after.ok)
    {
        c.structural = "the model's text could not be read whole";
        return c;
    }
    if (before.statements.size() != after.statements.size())
    {
        c.structural = "the model has a different number of statements";
        return c;
    }
    for (size_t n = 0; n < before.statements.size(); ++n)
    {
        const Statement& x = before.statements[n];
        const Statement& y = after.statements[n];
        if (x.kind != y.kind || x.name != y.name)
        {
            c.structural = "the model's statements differ (" + x.kind + " " + x.name + " / " + y.kind + " " + y.name + ")";
            return c;
        }
    }
    c.sameShape = true;
    for (size_t n = 0; n < before.statements.size(); ++n)
    {
        const Statement& x = before.statements[n];
        const Statement& y = after.statements[n];
        if (x.text == y.text) continue;
        if (x.kind == "set" || x.kind == "param") continue;
        const std::string what = x.kind + (x.name.empty() ? std::string() : " " + x.name);
        if (x.kind != "var" && x.kind != "subto" && x.kind != "minimize" && x.kind != "maximize")
        {
            c.structural = what + " changed";
            return c;
        }
        if (x.tokens.size() != y.tokens.size())
        {
            c.structural = what + " changed beyond its numbers";
            return c;
        }
        for (size_t i = 0; i < x.tokens.size(); ++i)
        {
            const Token& p = x.tokens[i];
            const Token& q = y.tokens[i];
            if (p.kind != q.kind || (p.kind != Token::Number && p.text != q.text))
            {
                c.structural = what + " changed beyond its numbers";
                return c;
            }
            if (p.kind != Token::Number || p.text == q.text) continue;
            if (p.role == RoleNone || (p.role & ~kValueRoles) != 0)
            {
                c.structural = what + ": the number " + p.text + " -> " + q.text + " stands at a " +
                               roleWords(p.role == RoleNone ? RoleStructural : p.role) + " position";
                return c;
            }
            c.roles |= p.role;
            c.statements.insert(n);
        }
    }
    return c;
}
}
