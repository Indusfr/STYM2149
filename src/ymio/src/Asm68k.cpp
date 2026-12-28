// STYM2149 — ymio: a small 68000 assembler for STYMREPL.S
// Programming: Pascal 'Indus' Nowak (with Claude's help).
// Copyright © 2026 Indus / PRISM. AGPLv3.
//
// See Asm68k.h. Three steps: the source's lines read, its conditionals and REPTs worked out, into statements (labels,
// instructions, data); the addresses laid out again and again, an unsized branch growing from its short form to its
// word form where it does not reach, until nothing changes (as GNU as relaxes them: they only grow); then the bytes.
// What changes the size of an instruction other than a branch (a displacement of 0, a short absolute address, ADDQ,
// MOVEQ) is decided on the values of EQUs and numbers alone, never of labels, so that it does not move between passes.
#include "ymio/Asm68k.h"

#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <map>
#include <memory>
#include <optional>

namespace stym::ymio {
namespace {

std::string lower(std::string_view s) {
    std::string r(s);
    for (char& c : r) c = char(std::tolower(static_cast<unsigned char>(c)));
    return r;
}
bool isIdStart(char c) { return std::isalpha(static_cast<unsigned char>(c)) || c == '_'; }
bool isId(char c) { return std::isalnum(static_cast<unsigned char>(c)) || c == '_'; }
std::string_view trim(std::string_view s) {
    while (!s.empty() && std::isspace(static_cast<unsigned char>(s.front()))) s.remove_prefix(1);
    while (!s.empty() && std::isspace(static_cast<unsigned char>(s.back()))) s.remove_suffix(1);
    return s;
}

struct AsmError {
    std::string what;
};

// ---- Expressions ----

struct Expr {
    enum Kind : uint8_t { Num, Sym, Here, Neg, Cpl, Bin } kind = Num;
    int64_t num = 0;
    std::string sym;
    std::string op;
    std::shared_ptr<Expr> a, b;
};
using ExprP = std::shared_ptr<Expr>;

// The value of an expression; `label`: it depends on a label (an address that moves between passes), so that it may
// not choose the size of an instruction.
struct Val {
    int64_t v = 0;
    bool label = false;
};

class ExprParser {
public:
    explicit ExprParser(std::string_view s) : s_(s) {}
    ExprP parse() {
        ExprP e = level1();
        skip();
        if (i_ != s_.size()) throw AsmError{"unexpected '" + std::string(s_.substr(i_)) + "' in expression"};
        return e;
    }

private:
    void skip() {
        while (i_ < s_.size() && std::isspace(static_cast<unsigned char>(s_[i_]))) ++i_;
    }
    bool eat(std::string_view t) {
        skip();
        if (s_.substr(i_, t.size()) == t) {
            i_ += t.size();
            return true;
        }
        return false;
    }
    static ExprP bin(std::string op, ExprP a, ExprP b) {
        auto e = std::make_shared<Expr>();
        e->kind = Expr::Bin;
        e->op = std::move(op);
        e->a = std::move(a);
        e->b = std::move(b);
        return e;
    }
    // GNU as: + and - lowest, then | & ^ !, then * / % << >>.
    ExprP level1() {
        ExprP e = level2();
        for (;;) {
            if (eat("+")) e = bin("+", e, level2());
            else if (eat("-")) e = bin("-", e, level2());
            else return e;
        }
    }
    ExprP level2() {
        ExprP e = level3();
        for (;;) {
            if (eat("|")) e = bin("|", e, level3());
            else if (eat("&")) e = bin("&", e, level3());
            else if (eat("^")) e = bin("^", e, level3());
            else if (eat("!")) e = bin("!", e, level3());
            else return e;
        }
    }
    ExprP level3() {
        ExprP e = unary();
        for (;;) {
            if (eat("<<")) e = bin("<<", e, unary());
            else if (eat(">>")) e = bin(">>", e, unary());
            else if (eat("*")) e = bin("*", e, unary());
            else if (eat("/")) e = bin("/", e, unary());
            else if (eat("%")) e = bin("%", e, unary());
            else return e;
        }
    }
    ExprP unary() {
        if (eat("-")) {
            auto e = std::make_shared<Expr>();
            e->kind = Expr::Neg;
            e->a = unary();
            return e;
        }
        if (eat("~")) {
            auto e = std::make_shared<Expr>();
            e->kind = Expr::Cpl;
            e->a = unary();
            return e;
        }
        if (eat("+")) return unary();
        return primary();
    }
    ExprP primary() {
        skip();
        if (eat("(")) {
            ExprP e = level1();
            if (!eat(")")) throw AsmError{"missing ')'"};
            return e;
        }
        auto e = std::make_shared<Expr>();
        if (i_ >= s_.size()) throw AsmError{"missing value in expression"};
        const char c = s_[i_];
        if (c == '$' || c == '%' || std::isdigit(static_cast<unsigned char>(c))) {
            const int base = c == '$' ? 16 : c == '%' ? 2 : 10;
            if (base != 10) ++i_;
            const size_t start = i_;
            uint64_t v = 0;
            while (i_ < s_.size() && std::isxdigit(static_cast<unsigned char>(s_[i_]))) {
                const char d = char(std::tolower(static_cast<unsigned char>(s_[i_])));
                const int digit = std::isdigit(static_cast<unsigned char>(d)) ? d - '0' : d - 'a' + 10;
                if (digit >= base) break;
                v = v * uint64_t(base) + uint64_t(digit);
                ++i_;
            }
            if (i_ == start) throw AsmError{"bad number"};
            e->num = int64_t(v);
            return e;
        }
        if (c == '*') {
            ++i_;
            e->kind = Expr::Here;
            return e;
        }
        if (isIdStart(c) || c == '.') {
            const size_t start = i_;
            ++i_;
            while (i_ < s_.size() && isId(s_[i_])) ++i_;
            e->kind = Expr::Sym;
            e->sym = std::string(s_.substr(start, i_ - start));
            return e;
        }
        throw AsmError{std::string("unexpected '") + c + "' in expression"};
    }

    std::string_view s_;
    size_t i_ = 0;
};

ExprP parseExpr(std::string_view s) { return ExprParser(trim(s)).parse(); }

// ---- Operands ----

enum class Mode : uint8_t { Dn, An, Ind, Post, Pre, Disp, Index, Abs, PcDisp, PcIndex, Imm, Sr, Ccr, Usp, List };

struct Operand {
    Mode mode = Mode::Dn;
    int reg = 0;          // Dn, An, the base of Ind to Index
    ExprP e;              // displacement, address or immediate
    int xreg = 0;         // index register: 0-7 Dn, 8-15 An
    bool xlong = false;   // index .l
    int absSize = 0;      // 0: as the value needs, 2: .w, 4: .l
    uint16_t mask = 0;    // List: bit 0 d0 ... bit 15 a7
};

// A register name: 0-7 d0-d7, 8-15 a0-a7 (sp a7), 16 pc, 17 sr, 18 ccr, 19 usp; -1 none.
int regOf(std::string_view s) {
    const std::string l = lower(trim(s));
    if (l == "sp") return 15;
    if (l == "pc") return 16;
    if (l == "sr") return 17;
    if (l == "ccr") return 18;
    if (l == "usp") return 19;
    if (l.size() == 2 && (l[0] == 'd' || l[0] == 'a') && l[1] >= '0' && l[1] <= '7')
        return (l[0] == 'a' ? 8 : 0) + (l[1] - '0');
    return -1;
}

std::optional<uint16_t> regList(std::string_view s) {
    uint16_t mask = 0;
    size_t i = 0;
    while (i <= s.size()) {
        size_t j = s.find('/', i);
        if (j == std::string_view::npos) j = s.size();
        const std::string_view part = s.substr(i, j - i);
        const size_t dash = part.find('-');
        if (dash == std::string_view::npos) {
            const int r = regOf(part);
            if (r < 0 || r > 15) return std::nullopt;
            mask = uint16_t(mask | 1u << r);
        } else {
            const int a = regOf(part.substr(0, dash)), b = regOf(part.substr(dash + 1));
            if (a < 0 || a > 15 || b < 0 || b > 15 || b < a) return std::nullopt;
            for (int r = a; r <= b; ++r) mask = uint16_t(mask | 1u << r);
        }
        i = j + 1;
    }
    return mask;
}

Operand parseOperand(std::string_view text) {
    const std::string_view s = trim(text);
    Operand o;
    if (s.empty()) throw AsmError{"missing operand"};
    if (s[0] == '#') {
        o.mode = Mode::Imm;
        o.e = parseExpr(s.substr(1));
        return o;
    }
    if (const int r = regOf(s); r >= 0) {
        if (r < 8) o.mode = Mode::Dn, o.reg = r;
        else if (r < 16) o.mode = Mode::An, o.reg = r - 8;
        else if (r == 17) o.mode = Mode::Sr;
        else if (r == 18) o.mode = Mode::Ccr;
        else if (r == 19) o.mode = Mode::Usp;
        else throw AsmError{"pc alone is no operand"};
        return o;
    }
    if (s.find_first_of("/") != std::string_view::npos || (s.find('-') != std::string_view::npos && s.find('(') == std::string_view::npos)) {
        if (const auto m = regList(s)) {
            o.mode = Mode::List;
            o.mask = *m;
            return o;
        }
    }
    if (s.size() >= 4 && s[0] == '-' && s[1] == '(' && s.back() == ')') {
        const int r = regOf(s.substr(2, s.size() - 3));
        if (r >= 8 && r < 16) {
            o.mode = Mode::Pre;
            o.reg = r - 8;
            return o;
        }
    }
    if (s.size() >= 4 && s[0] == '(' && s.substr(s.size() - 2) == ")+") {
        const int r = regOf(s.substr(1, s.size() - 3));
        if (r >= 8 && r < 16) {
            o.mode = Mode::Post;
            o.reg = r - 8;
            return o;
        }
    }
    if (s.back() == ')') {
        // The register group: the '(' that matches the last ')'.
        int depth = 0;
        size_t open = std::string_view::npos;
        for (size_t i = s.size(); i-- > 0;) {
            if (s[i] == ')') ++depth;
            else if (s[i] == '(' && --depth == 0) {
                open = i;
                break;
            }
        }
        if (open == std::string_view::npos) throw AsmError{"unbalanced parentheses"};
        const std::string_view inner = s.substr(open + 1, s.size() - open - 2);
        const std::string_view disp = trim(s.substr(0, open));
        const size_t comma = inner.find(',');
        const int base = regOf(comma == std::string_view::npos ? inner : inner.substr(0, comma));
        if (base >= 8 && base <= 16) {  // An or pc
            const auto e0 = std::make_shared<Expr>();
            o.e = disp.empty() ? e0 : parseExpr(disp);
            if (comma == std::string_view::npos) {
                if (base == 16) o.mode = Mode::PcDisp;
                else if (disp.empty()) o.mode = Mode::Ind, o.reg = base - 8;
                else o.mode = Mode::Disp, o.reg = base - 8;
                return o;
            }
            std::string_view x = trim(inner.substr(comma + 1));
            bool xl = false;
            if (x.size() > 2 && x[x.size() - 2] == '.') {
                const char sz = char(std::tolower(static_cast<unsigned char>(x.back())));
                if (sz != 'w' && sz != 'l') throw AsmError{"bad index size"};
                xl = sz == 'l';
                x = x.substr(0, x.size() - 2);
            } else {
                xl = true;  // GNU as --mri: an index without its size is long
            }
            const int xr = regOf(x);
            if (xr < 0 || xr > 15) throw AsmError{"bad index register"};
            o.mode = base == 16 ? Mode::PcIndex : Mode::Index;
            o.reg = base == 16 ? 0 : base - 8;
            o.xreg = xr;
            o.xlong = xl;
            return o;
        }
        // Otherwise an expression in parentheses: an absolute address.
    }
    o.mode = Mode::Abs;
    std::string_view a = s;
    if (a.size() > 2 && a[a.size() - 2] == '.') {
        const char sz = char(std::tolower(static_cast<unsigned char>(a.back())));
        if (sz == 'w' || sz == 'l') {
            o.absSize = sz == 'w' ? 2 : 4;
            a = a.substr(0, a.size() - 2);
        }
    }
    o.e = parseExpr(a);
    return o;
}

std::vector<std::string_view> splitOperands(std::string_view s) {
    std::vector<std::string_view> out;
    int depth = 0;
    size_t start = 0;
    for (size_t i = 0; i < s.size(); ++i) {
        if (s[i] == '(') ++depth;
        else if (s[i] == ')') --depth;
        else if (s[i] == ',' && depth == 0) {
            out.push_back(s.substr(start, i - start));
            start = i + 1;
        }
    }
    if (!trim(s).empty()) out.push_back(s.substr(start));
    return out;
}

// ---- Statements ----

struct Stmt {
    enum Kind : uint8_t { Label, Insn, DcB, DcW, DcL, DsB, Even } kind = Insn;
    int line = 0;
    std::string label;          // Label
    std::string mn;             // Insn: the mnemonic without its size, lower case
    char size = 0;              // 'b', 'w', 'l', 's' or 0
    std::vector<Operand> ops;   // Insn
    std::vector<ExprP> data;    // DcB, DcW, DcL, DsB
    bool shortBranch = true;    // an unsized branch: its short form (relaxation)
    uint32_t addr = 0;
    uint32_t bytes = 0;
};

// The condition code of a Bcc, DBcc or Scc after its first letter(s); -1 none.
int condOf(std::string_view c) {
    static constexpr std::pair<std::string_view, int> kCc[] = {
        {"t", 0},   {"ra", 0},  {"f", 1},   {"sr", 1},  {"hi", 2},  {"ls", 3},  {"cc", 4},  {"hs", 4},  {"cs", 5},
        {"lo", 5},  {"ne", 6},  {"eq", 7},  {"vc", 8},  {"vs", 9},  {"pl", 10}, {"mi", 11}, {"ge", 12}, {"lt", 13},
        {"gt", 14}, {"le", 15}};
    for (const auto& [n, v] : kCc)
        if (n == c) return v;
    return -1;
}

class Assembler {
public:
    explicit Assembler(std::span<const std::pair<std::string, int32_t>> equs) {
        for (const auto& [name, value] : equs) overrides_[name] = value;
    }

    Asm68kResult run(std::string_view source) {
        Asm68kResult r;
        try {
            std::vector<std::pair<int, std::string_view>> lines;
            int n = 0;
            size_t i = 0;
            while (i <= source.size()) {
                size_t j = source.find('\n', i);
                if (j == std::string_view::npos) j = source.size();
                std::string_view l = source.substr(i, j - i);
                if (!l.empty() && l.back() == '\r') l.remove_suffix(1);
                lines.emplace_back(++n, l);
                i = j + 1;
            }
            process(lines, 0, lines.size());
            if (!conds_.empty()) throw AsmError{"ifne/ifeq without endc"};
            for (const auto& [name, value] : overrides_)
                if (!overridden_.count(name)) throw AsmError{"no EQU named " + name};
            layout();
            r.bytes = emit();
        } catch (const AsmError& e) {
            r.bytes.clear();
            r.error = line_ ? "line " + std::to_string(line_) + ": " + e.what : e.what;
        }
        return r;
    }

private:
    struct Symbol {
        bool isLabel = false;
        size_t stmt = 0;  // a label: its statement
        ExprP e;          // an EQU
        bool busy = false;
        int line = 0;
    };
    struct Cond {
        bool active;      // this branch is assembled
        bool parent;      // the enclosing one is
        bool elseSeen;
    };

    bool active() const { return conds_.empty() || conds_.back().active; }

    // ---- Reading ----

    void process(const std::vector<std::pair<int, std::string_view>>& lines, size_t from, size_t to) {
        for (size_t k = from; k < to; ++k) {
            line_ = lines[k].first;
            std::string_view l = lines[k].second;
            if (l.empty() || l[0] == '*' || l[0] == ';') continue;
            if (const size_t c = l.find(';'); c != std::string_view::npos) l = l.substr(0, c);
            std::string label;
            size_t i = 0;
            if (!std::isspace(static_cast<unsigned char>(l[0]))) {
                while (i < l.size() && !std::isspace(static_cast<unsigned char>(l[i])) && l[i] != ':') ++i;
                label = std::string(l.substr(0, i));
                if (i < l.size() && l[i] == ':') ++i;
            }
            while (i < l.size() && std::isspace(static_cast<unsigned char>(l[i]))) ++i;
            size_t j = i;
            while (j < l.size() && !std::isspace(static_cast<unsigned char>(l[j]))) ++j;
            const std::string mnFull = lower(l.substr(i, j - i));
            while (j < l.size() && std::isspace(static_cast<unsigned char>(l[j]))) ++j;
            // GNU as --mri: the operands end at the first blank outside parentheses.
            size_t e = j;
            int depth = 0;
            while (e < l.size() && (depth > 0 || !std::isspace(static_cast<unsigned char>(l[e])))) {
                if (l[e] == '(') ++depth;
                else if (l[e] == ')') --depth;
                ++e;
            }
            const std::string_view operands = l.substr(j, e - j);

            // Conditionals, followed even where nothing is assembled.
            if (mnFull == "ifne" || mnFull == "ifeq") {
                const bool parent = active();
                bool on = false;
                if (parent) {
                    const Val v = eval(*parseExpr(operands), 0, false);
                    if (v.label) throw AsmError{"a condition may not depend on a label"};
                    on = mnFull == "ifne" ? v.v != 0 : v.v == 0;
                }
                conds_.push_back({parent && on, parent, false});
                continue;
            }
            if (mnFull == "else") {
                if (conds_.empty() || conds_.back().elseSeen) throw AsmError{"else without ifne/ifeq"};
                Cond& c = conds_.back();
                c.elseSeen = true;
                c.active = c.parent && !c.active;
                continue;
            }
            if (mnFull == "endc") {
                if (conds_.empty()) throw AsmError{"endc without ifne/ifeq"};
                conds_.pop_back();
                continue;
            }
            if (!active()) continue;
            if (mnFull == "rept") {
                const Val v = eval(*parseExpr(operands), 0, false);
                if (v.label || v.v < 0) throw AsmError{"bad rept count"};
                size_t end = k + 1;
                for (int nest = 1; end < to; ++end) {
                    std::string_view m = trim(lines[end].second);
                    if (const size_t c = m.find(';'); c != std::string_view::npos) m = trim(m.substr(0, c));
                    const std::string w = lower(m.substr(0, m.find_first_of(" \t")));
                    if (w == "rept") ++nest;
                    else if (w == "endr" && --nest == 0) break;
                }
                if (end >= to) throw AsmError{"rept without endr"};
                for (int64_t t = 0; t < v.v; ++t) process(lines, k + 1, end);
                k = end;
                continue;
            }
            if (mnFull == "endr") throw AsmError{"endr without rept"};
            if (mnFull == "equ") {
                if (label.empty()) throw AsmError{"equ without a name"};
                if (syms_.count(label)) throw AsmError{label + " defined twice"};
                Symbol s;
                s.line = line_;
                if (const auto o = overrides_.find(label); o != overrides_.end()) {
                    s.e = std::make_shared<Expr>();
                    s.e->num = o->second;
                    overridden_.insert({label, true});
                } else {
                    s.e = parseExpr(operands);
                }
                syms_[label] = s;
                continue;
            }
            if (!label.empty()) {
                if (syms_.count(label)) throw AsmError{label + " defined twice"};
                Symbol s;
                s.isLabel = true;
                s.stmt = stmts_.size();
                s.line = line_;
                syms_[label] = s;
                Stmt st;
                st.kind = Stmt::Label;
                st.line = line_;
                st.label = label;
                stmts_.push_back(std::move(st));
            }
            if (mnFull.empty()) continue;
            Stmt st;
            st.line = line_;
            std::string mn = mnFull;
            if (const size_t dot = mn.find('.'); dot != std::string::npos) {
                const std::string sz = mn.substr(dot + 1);
                mn = mn.substr(0, dot);
                if (sz != "b" && sz != "w" && sz != "l" && sz != "s") throw AsmError{"bad size ." + sz};
                st.size = sz[0];
            }
            if (mn == "dc" || mn == "ds") {
                for (const std::string_view d : splitOperands(operands)) st.data.push_back(parseExpr(d));
                if (mn == "ds") {
                    if (st.size != 'b' || st.data.size() != 1) throw AsmError{"only ds.b n"};
                    st.kind = Stmt::DsB;
                } else {
                    st.kind = st.size == 'b' ? Stmt::DcB : st.size == 'l' ? Stmt::DcL : Stmt::DcW;
                }
            } else if (mn == "even") {
                st.kind = Stmt::Even;
            } else {
                st.kind = Stmt::Insn;
                st.mn = mn;
                for (const std::string_view o : splitOperands(operands)) st.ops.push_back(parseOperand(o));
            }
            stmts_.push_back(std::move(st));
        }
    }

    // ---- Values ----

    Val eval(const Expr& e, uint32_t here, bool sizing) {
        switch (e.kind) {
        case Expr::Num: return {e.num, false};
        case Expr::Here: return {int64_t(here), true};
        case Expr::Neg: {
            const Val a = eval(*e.a, here, sizing);
            return {-a.v, a.label};
        }
        case Expr::Cpl: {
            const Val a = eval(*e.a, here, sizing);
            return {~a.v, a.label};
        }
        case Expr::Sym: {
            const auto it = syms_.find(e.sym);
            if (it == syms_.end()) throw AsmError{"undefined symbol " + e.sym};
            Symbol& s = it->second;
            if (s.isLabel) {
                if (!laidOut_ && !sizing) throw AsmError{"label " + e.sym + " used before the layout"};
                return {int64_t(stmts_[s.stmt].addr), true};
            }
            if (s.busy) throw AsmError{"circular definition of " + e.sym};
            s.busy = true;
            const Val v = eval(*s.e, here, sizing);
            s.busy = false;
            return v;
        }
        case Expr::Bin: {
            const Val a = eval(*e.a, here, sizing), b = eval(*e.b, here, sizing);
            Val r{0, a.label || b.label};
            const std::string& op = e.op;
            if (op == "+") r.v = a.v + b.v;
            else if (op == "-") r.v = a.v - b.v;
            else if (op == "*") r.v = a.v * b.v;
            else if (op == "/" || op == "%") {
                if (b.v == 0) {
                    if (sizing) return r;
                    throw AsmError{"division by zero"};
                }
                r.v = op == "/" ? a.v / b.v : a.v % b.v;
            } else if (op == "<<") r.v = int64_t(uint64_t(a.v) << (b.v & 63));
            else if (op == ">>") r.v = a.v >> (b.v & 63);
            else if (op == "&") r.v = a.v & b.v;
            else if (op == "|") r.v = a.v | b.v;
            else if (op == "^") r.v = a.v ^ b.v;
            else if (op == "!") r.v = a.v | ~b.v;
            return r;
        }
        }
        return {};
    }

    // ---- Encoding ----

    // The output of one statement: its words (or bytes for data).
    struct Out {
        std::vector<uint8_t> b;
        void w(uint32_t v) {
            b.push_back(uint8_t(v >> 8));
            b.push_back(uint8_t(v));
        }
        void l(uint32_t v) {
            w(v >> 16);
            w(v & 0xffff);
        }
    };

    static int sizeCode(int bytes) { return bytes == 1 ? 0 : bytes == 2 ? 1 : 2; }
    static bool fits16(int64_t v) {
        const int64_t s = int32_t(uint32_t(v));
        return s >= -32768 && s <= 32767;
    }

    // An effective address: its mode and register in `mr` (mode << 3 | reg), its extension words in `ext`, which
    // start at `extAt`.
    void ea(const Operand& o, int bytes, uint32_t extAt, bool sizing, int& mr, Out& ext) {
        switch (o.mode) {
        case Mode::Dn: mr = o.reg; return;
        case Mode::An: mr = 8 | o.reg; return;
        case Mode::Ind: mr = 0x10 | o.reg; return;
        case Mode::Post: mr = 0x18 | o.reg; return;
        case Mode::Pre: mr = 0x20 | o.reg; return;
        case Mode::Disp: {
            const Val v = eval(*o.e, extAt - 2, sizing);
            if (!v.label && v.v == 0) {  // (GNU as: 0(An) is (An))
                mr = 0x10 | o.reg;
                return;
            }
            if (!sizing && !fits16(v.v)) throw AsmError{"displacement out of range"};
            mr = 0x28 | o.reg;
            ext.w(uint32_t(v.v) & 0xffff);
            return;
        }
        case Mode::Index:
        case Mode::PcIndex: {
            Val v = eval(*o.e, extAt - 2, sizing);
            if (o.mode == Mode::PcIndex) v.v -= int64_t(extAt);
            if (!sizing && (v.v < -128 || v.v > 127)) throw AsmError{"index displacement out of range"};
            mr = o.mode == Mode::PcIndex ? 0x3b : 0x30 | o.reg;
            ext.w(uint32_t((o.xreg >= 8 ? 0x8000 : 0) | (o.xreg & 7) << 12 | (o.xlong ? 0x800 : 0) | (uint32_t(v.v) & 0xff)));
            return;
        }
        case Mode::PcDisp: {
            const Val v = eval(*o.e, extAt - 2, sizing);
            const int64_t d = v.v - int64_t(extAt);
            if (!sizing && !fits16(d)) throw AsmError{"pc displacement out of range"};
            mr = 0x3a;
            ext.w(uint32_t(d) & 0xffff);
            return;
        }
        case Mode::Abs: {
            const Val v = eval(*o.e, extAt - 2, sizing);
            if (v.label && !o.absSize) throw AsmError{"absolute address of a label (use (pc))"};
            const bool word = o.absSize == 2 || (o.absSize == 0 && fits16(v.v));
            if (word) {
                if (!sizing && !fits16(v.v)) throw AsmError{"short address out of range"};
                mr = 0x38;
                ext.w(uint32_t(v.v) & 0xffff);
            } else {
                mr = 0x39;
                ext.l(uint32_t(v.v));
            }
            return;
        }
        case Mode::Imm: {
            const Val v = eval(*o.e, extAt - 2, sizing);
            mr = 0x3c;
            imm(v.v, bytes, sizing, ext);
            return;
        }
        default: throw AsmError{"operand not allowed here"};
        }
    }
    static void imm(int64_t v, int bytes, bool sizing, Out& ext) {
        if (bytes == 1) {
            if (!sizing && (v < -128 || v > 255)) throw AsmError{"byte immediate out of range"};
            ext.w(uint32_t(v) & 0xffff);  // (GNU as: a negative byte sign-extended in its word)
        } else if (bytes == 2) {
            if (!sizing && (v < -32768 || v > 65535)) throw AsmError{"word immediate out of range"};
            ext.w(uint32_t(v) & 0xffff);
        } else {
            ext.l(uint32_t(v));
        }
    }
    static bool isAlterableData(const Operand& o) {
        return o.mode != Mode::An && o.mode != Mode::Imm && o.mode != Mode::PcDisp && o.mode != Mode::PcIndex;
    }
    // The value of an immediate when it is a plain number (no label), to choose a shorter instruction.
    std::optional<int64_t> constImm(const Operand& o, uint32_t at, bool sizing) {
        if (o.mode != Mode::Imm) return std::nullopt;
        const Val v = eval(*o.e, at, sizing);
        if (v.label) return std::nullopt;
        return v.v;
    }

    void need(const Stmt& s, size_t n) const {
        if (s.ops.size() != n) throw AsmError{s.mn + ": " + std::to_string(n) + " operand(s) expected"};
    }

    // op, then ea(src) at pc + 2 (+ the words already written).
    void opEa(Out& out, uint32_t pc, uint32_t opcode, const Operand& o, int bytes, bool sizing) {
        Out ext;
        int mr = 0;
        ea(o, bytes, pc + 2, sizing, mr, ext);
        out.w(opcode | uint32_t(mr));
        out.b.insert(out.b.end(), ext.b.begin(), ext.b.end());
    }
    // op, an immediate, then ea(dst).
    void opImmEa(Out& out, uint32_t pc, uint32_t opcode, int64_t v, int bytes, const Operand& d, bool sizing) {
        Out im;
        imm(v, bytes, sizing, im);
        Out ext;
        int mr = 0;
        ea(d, bytes, pc + 2 + uint32_t(im.b.size()), sizing, mr, ext);
        out.w(opcode | uint32_t(mr));
        out.b.insert(out.b.end(), im.b.begin(), im.b.end());
        out.b.insert(out.b.end(), ext.b.begin(), ext.b.end());
    }

    Out encode(Stmt& s, uint32_t pc, bool sizing) {
        Out out;
        const std::string& mn = s.mn;
        int bytes = s.size == 'b' ? 1 : s.size == 'l' ? 4 : 2;
        auto opsz = [&](int b) { return uint32_t(sizeCode(b)) << 6; };
        auto target = [&](const Operand& o) {
            if (o.mode != Mode::Abs) throw AsmError{mn + ": a label expected"};
            return eval(*o.e, pc, sizing).v;
        };

        // Branches.
        if (mn == "bra" || mn == "bsr" || (mn.size() == 3 && mn[0] == 'b' && condOf(mn.substr(1)) >= 2)) {
            need(s, 1);
            const int cc = mn == "bra" ? 0 : mn == "bsr" ? 1 : condOf(mn.substr(1));
            const int64_t d = target(s.ops[0]) - int64_t(pc + 2);
            const bool shortForm = s.size == 's' || s.size == 'b' || (s.size == 0 && s.shortBranch);
            if (shortForm) {
                if (!sizing && (d < -128 || d > 127 || d == 0)) throw AsmError{"short branch out of range"};
                out.w(0x6000u | uint32_t(cc) << 8 | (uint32_t(d) & 0xff));
            } else {
                if (!sizing && !fits16(d)) throw AsmError{"branch out of range"};
                out.w(0x6000u | uint32_t(cc) << 8);
                out.w(uint32_t(d) & 0xffff);
            }
            return out;
        }
        if (mn.size() >= 3 && mn[0] == 'd' && mn[1] == 'b' && condOf(mn.substr(2)) >= 0 && mn != "db") {
            need(s, 2);
            const int cc = mn == "dbra" ? 1 : condOf(mn.substr(2));
            if (s.ops[0].mode != Mode::Dn) throw AsmError{"dbcc: a data register first"};
            const int64_t d = target(s.ops[1]) - int64_t(pc + 2);
            if (!sizing && !fits16(d)) throw AsmError{"dbcc out of range"};
            out.w(0x50c8u | uint32_t(cc) << 8 | uint32_t(s.ops[0].reg));
            out.w(uint32_t(d) & 0xffff);
            return out;
        }
        if (mn.size() >= 2 && mn[0] == 's' && condOf(mn.substr(1)) >= 0 && mn != "sub" && mn != "swap" && mn != "suba" &&
            mn != "subq" && mn != "subi" && mn != "subx") {
            need(s, 1);
            opEa(out, pc, 0x50c0u | uint32_t(condOf(mn.substr(1))) << 8, s.ops[0], 1, sizing);
            return out;
        }

        if (mn == "rts") return out.w(0x4e75), out;
        if (mn == "rte") return out.w(0x4e73), out;
        if (mn == "rtr") return out.w(0x4e77), out;
        if (mn == "nop") return out.w(0x4e71), out;
        if (mn == "illegal") return out.w(0x4afc), out;

        if (mn == "moveq") {
            need(s, 2);
            const Val v = eval(*s.ops[0].e, pc, sizing);
            if (s.ops[0].mode != Mode::Imm || s.ops[1].mode != Mode::Dn) throw AsmError{"moveq #n,Dn"};
            if (!sizing && (v.v < -128 || v.v > 127)) throw AsmError{"moveq out of range"};
            out.w(0x7000u | uint32_t(s.ops[1].reg) << 9 | (uint32_t(v.v) & 0xff));
            return out;
        }
        if (mn == "move" || mn == "movea") {
            need(s, 2);
            const Operand &src = s.ops[0], &dst = s.ops[1];
            if (dst.mode == Mode::Sr || dst.mode == Mode::Ccr) {
                opEa(out, pc, dst.mode == Mode::Sr ? 0x46c0 : 0x44c0, src, 2, sizing);
                return out;
            }
            if (src.mode == Mode::Sr) {
                opEa(out, pc, 0x40c0, dst, 2, sizing);
                return out;
            }
            if (dst.mode == Mode::An) {
                if (bytes == 1) throw AsmError{"movea.b"};
                opEa(out, pc, (bytes == 4 ? 0x2000u : 0x3000u) | uint32_t(dst.reg) << 9 | 0x40u, src, bytes, sizing);
                return out;
            }
            if (bytes == 4 && dst.mode == Mode::Dn && mn == "move")
                if (const auto v = constImm(src, pc, sizing); v && *v >= -128 && *v <= 127) {
                    out.w(0x7000u | uint32_t(dst.reg) << 9 | (uint32_t(*v) & 0xff));
                    return out;
                }
            Out se;
            int smr = 0;
            ea(src, bytes, pc + 2, sizing, smr, se);
            Out de;
            int dmr = 0;
            if (!isAlterableData(dst)) throw AsmError{"move: bad destination"};
            ea(dst, bytes, pc + 2 + uint32_t(se.b.size()), sizing, dmr, de);
            const uint32_t sc = bytes == 1 ? 1 : bytes == 2 ? 3 : 2;
            out.w(sc << 12 | uint32_t(dmr & 7) << 9 | uint32_t(dmr >> 3) << 6 | uint32_t(smr));
            out.b.insert(out.b.end(), se.b.begin(), se.b.end());
            out.b.insert(out.b.end(), de.b.begin(), de.b.end());
            return out;
        }
        if (mn == "lea" || mn == "pea" || mn == "jmp" || mn == "jsr") {
            if (mn == "lea") {
                need(s, 2);
                if (s.ops[1].mode != Mode::An) throw AsmError{"lea ea,An"};
                opEa(out, pc, 0x41c0u | uint32_t(s.ops[1].reg) << 9, s.ops[0], 4, sizing);
            } else {
                need(s, 1);
                opEa(out, pc, mn == "pea" ? 0x4840u : mn == "jmp" ? 0x4ec0u : 0x4e80u, s.ops[0], 4, sizing);
            }
            return out;
        }
        if (mn == "add" || mn == "sub" || mn == "adda" || mn == "suba" || mn == "addi" || mn == "subi" || mn == "addq" ||
            mn == "subq") {
            need(s, 2);
            const bool add = mn[0] == 'a';
            const Operand &src = s.ops[0], &dst = s.ops[1];
            const auto q = constImm(src, pc, sizing);
            const bool quick = mn == "addq" || mn == "subq" ||
                               (q && *q >= 1 && *q <= 8 && mn != "addi" && mn != "subi" && mn != "adda" && mn != "suba");
            if (quick) {
                const int64_t v = eval(*src.e, pc, sizing).v;
                if (!sizing && (v < 1 || v > 8)) throw AsmError{"addq/subq #1-8"};
                opEa(out, pc, 0x5000u | (add ? 0u : 0x100u) | (uint32_t(v) & 7) << 9 | opsz(bytes), dst, bytes, sizing);
                return out;
            }
            if (dst.mode == Mode::An || mn == "adda" || mn == "suba") {
                if (bytes == 1) throw AsmError{"adda.b"};
                opEa(out, pc, (add ? 0xd000u : 0x9000u) | uint32_t(dst.reg) << 9 | (bytes == 4 ? 0x1c0u : 0xc0u), src, bytes, sizing);
                return out;
            }
            if (src.mode == Mode::Imm) {
                opImmEa(out, pc, (add ? 0x0600u : 0x0400u) | opsz(bytes), eval(*src.e, pc, sizing).v, bytes, dst, sizing);
                return out;
            }
            if (dst.mode == Mode::Dn) {
                opEa(out, pc, (add ? 0xd000u : 0x9000u) | uint32_t(dst.reg) << 9 | opsz(bytes), src, bytes, sizing);
                return out;
            }
            if (src.mode != Mode::Dn) throw AsmError{mn + ": a data register expected"};
            opEa(out, pc, (add ? 0xd100u : 0x9100u) | uint32_t(src.reg) << 9 | opsz(bytes), dst, bytes, sizing);
            return out;
        }
        if (mn == "cmp" || mn == "cmpa" || mn == "cmpi") {
            need(s, 2);
            const Operand &src = s.ops[0], &dst = s.ops[1];
            if (dst.mode == Mode::An || mn == "cmpa") {
                opEa(out, pc, 0xb000u | uint32_t(dst.reg) << 9 | (bytes == 4 ? 0x1c0u : 0xc0u), src, bytes, sizing);
                return out;
            }
            if (src.mode == Mode::Imm) {
                opImmEa(out, pc, 0x0c00u | opsz(bytes), eval(*src.e, pc, sizing).v, bytes, dst, sizing);
                return out;
            }
            if (dst.mode != Mode::Dn) throw AsmError{"cmp ea,Dn"};
            opEa(out, pc, 0xb000u | uint32_t(dst.reg) << 9 | opsz(bytes), src, bytes, sizing);
            return out;
        }
        if (mn == "and" || mn == "or" || mn == "andi" || mn == "ori" || mn == "eor" || mn == "eori") {
            need(s, 2);
            const Operand &src = s.ops[0], &dst = s.ops[1];
            const uint32_t immOp = mn[0] == 'a' ? 0x0200u : mn[0] == 'o' ? 0x0000u : 0x0a00u;
            if (src.mode == Mode::Imm) {
                const int64_t v = eval(*src.e, pc, sizing).v;
                if (dst.mode == Mode::Ccr || dst.mode == Mode::Sr) {
                    out.w(immOp | (dst.mode == Mode::Ccr ? 0x3cu : 0x7cu));
                    imm(v, dst.mode == Mode::Ccr ? 1 : 2, sizing, out);
                    return out;
                }
                opImmEa(out, pc, immOp | opsz(bytes), v, bytes, dst, sizing);
                return out;
            }
            const uint32_t base = mn[0] == 'a' ? 0xc000u : mn[0] == 'o' ? 0x8000u : 0xb000u;
            if (mn[0] != 'e' && dst.mode == Mode::Dn) {
                opEa(out, pc, base | uint32_t(dst.reg) << 9 | opsz(bytes), src, bytes, sizing);
                return out;
            }
            if (src.mode != Mode::Dn) throw AsmError{mn + ": a data register expected"};
            opEa(out, pc, base | 0x100u | uint32_t(src.reg) << 9 | opsz(bytes), dst, bytes, sizing);
            return out;
        }
        if (mn == "tst" || mn == "clr" || mn == "neg" || mn == "not" || mn == "negx") {
            need(s, 1);
            const uint32_t op = mn == "tst" ? 0x4a00u : mn == "clr" ? 0x4200u : mn == "neg" ? 0x4400u : mn == "not" ? 0x4600u : 0x4000u;
            opEa(out, pc, op | opsz(bytes), s.ops[0], bytes, sizing);
            return out;
        }
        if (mn == "ext") {
            need(s, 1);
            if (s.ops[0].mode != Mode::Dn) throw AsmError{"ext Dn"};
            out.w((bytes == 4 ? 0x48c0u : 0x4880u) | uint32_t(s.ops[0].reg));
            return out;
        }
        if (mn == "swap") {
            need(s, 1);
            if (s.ops[0].mode != Mode::Dn) throw AsmError{"swap Dn"};
            out.w(0x4840u | uint32_t(s.ops[0].reg));
            return out;
        }
        if (mn == "mulu" || mn == "muls" || mn == "divu" || mn == "divs") {
            need(s, 2);
            if (s.ops[1].mode != Mode::Dn) throw AsmError{mn + " ea,Dn"};
            const uint32_t op = mn == "mulu" ? 0xc0c0u : mn == "muls" ? 0xc1c0u : mn == "divu" ? 0x80c0u : 0x81c0u;
            opEa(out, pc, op | uint32_t(s.ops[1].reg) << 9, s.ops[0], 2, sizing);
            return out;
        }
        if (mn == "addx" || mn == "subx") {
            need(s, 2);
            const Operand &src = s.ops[0], &dst = s.ops[1];
            const uint32_t base = mn == "addx" ? 0xd100u : 0x9100u;
            if (src.mode == Mode::Dn && dst.mode == Mode::Dn)
                out.w(base | uint32_t(dst.reg) << 9 | opsz(bytes) | uint32_t(src.reg));
            else if (src.mode == Mode::Pre && dst.mode == Mode::Pre)
                out.w(base | uint32_t(dst.reg) << 9 | opsz(bytes) | 8u | uint32_t(src.reg));
            else
                throw AsmError{mn + ": Dy,Dx or -(Ay),-(Ax)"};
            return out;
        }
        static constexpr std::pair<std::string_view, int> kShifts[] = {{"as", 0}, {"ls", 1}, {"rox", 2}, {"ro", 3}};
        for (const auto& [name, type] : kShifts)
            if (mn.size() == name.size() + 1 && mn.compare(0, name.size(), name) == 0 && (mn.back() == 'l' || mn.back() == 'r')) {
                const uint32_t dir = mn.back() == 'l' ? 0x100u : 0u;
                if (s.ops.size() == 1) {  // memory, by one
                    opEa(out, pc, 0xe0c0u | uint32_t(type) << 9 | dir, s.ops[0], 2, sizing);
                    return out;
                }
                need(s, 2);
                if (s.ops[1].mode != Mode::Dn) throw AsmError{mn + ": a data register to shift"};
                if (s.ops[0].mode == Mode::Imm) {
                    const int64_t n = eval(*s.ops[0].e, pc, sizing).v;
                    if (!sizing && (n < 1 || n > 8)) throw AsmError{"shift count 1-8"};
                    out.w(0xe000u | (uint32_t(n) & 7) << 9 | dir | opsz(bytes) | uint32_t(type) << 3 | uint32_t(s.ops[1].reg));
                } else if (s.ops[0].mode == Mode::Dn) {
                    out.w(0xe000u | uint32_t(s.ops[0].reg) << 9 | dir | opsz(bytes) | 0x20u | uint32_t(type) << 3 |
                          uint32_t(s.ops[1].reg));
                } else {
                    throw AsmError{mn + ": #n or Dn"};
                }
                return out;
            }
        if (mn == "btst" || mn == "bchg" || mn == "bclr" || mn == "bset") {
            need(s, 2);
            const uint32_t t = mn == "btst" ? 0u : mn == "bchg" ? 1u : mn == "bclr" ? 2u : 3u;
            if (s.ops[0].mode == Mode::Imm) {
                opImmEa(out, pc, 0x0800u | t << 6, eval(*s.ops[0].e, pc, sizing).v & 0xff, 1, s.ops[1], sizing);
            } else if (s.ops[0].mode == Mode::Dn) {
                opEa(out, pc, 0x0100u | uint32_t(s.ops[0].reg) << 9 | t << 6, s.ops[1], 1, sizing);
            } else {
                throw AsmError{mn + ": #n or Dn"};
            }
            return out;
        }
        if (mn == "movem") {
            need(s, 2);
            const bool toRegs = s.ops[1].mode == Mode::List || s.ops[1].mode == Mode::Dn || s.ops[1].mode == Mode::An;
            const Operand& regs = toRegs ? s.ops[1] : s.ops[0];
            const Operand& mem = toRegs ? s.ops[0] : s.ops[1];
            uint16_t mask = regs.mode == Mode::List ? regs.mask
                            : regs.mode == Mode::Dn  ? uint16_t(1u << regs.reg)
                            : regs.mode == Mode::An  ? uint16_t(1u << (regs.reg + 8))
                                                     : throw AsmError{"movem: registers expected"};
            if (mem.mode == Mode::Pre) {
                uint16_t r = 0;
                for (int k = 0; k < 16; ++k)
                    if (mask >> k & 1) r = uint16_t(r | 1u << (15 - k));
                mask = r;
            }
            Out ext;
            int mr = 0;
            ea(mem, bytes, pc + 4, sizing, mr, ext);
            out.w(0x4880u | (toRegs ? 0x400u : 0u) | (bytes == 4 ? 0x40u : 0u) | uint32_t(mr));
            out.w(mask);
            out.b.insert(out.b.end(), ext.b.begin(), ext.b.end());
            return out;
        }
        if (mn == "movep") {
            need(s, 2);
            const bool toMem = s.ops[0].mode == Mode::Dn;
            const Operand& d = toMem ? s.ops[0] : s.ops[1];
            const Operand& m = toMem ? s.ops[1] : s.ops[0];
            if (d.mode != Mode::Dn || (m.mode != Mode::Disp && m.mode != Mode::Ind)) throw AsmError{"movep Dn,d(An)"};
            const int64_t disp = m.mode == Mode::Ind ? 0 : eval(*m.e, pc, sizing).v;
            const uint32_t opmode = (toMem ? 6u : 4u) + (bytes == 4 ? 1u : 0u);
            out.w(0x0008u | uint32_t(d.reg) << 9 | opmode << 6 | uint32_t(m.reg));
            out.w(uint32_t(disp) & 0xffff);
            return out;
        }
        if (mn == "exg") {
            need(s, 2);
            const Operand &x = s.ops[0], &y = s.ops[1];
            if (x.mode == Mode::Dn && y.mode == Mode::Dn) out.w(0xc140u | uint32_t(x.reg) << 9 | uint32_t(y.reg));
            else if (x.mode == Mode::An && y.mode == Mode::An) out.w(0xc148u | uint32_t(x.reg) << 9 | uint32_t(y.reg));
            else if (x.mode == Mode::Dn && y.mode == Mode::An) out.w(0xc188u | uint32_t(x.reg) << 9 | uint32_t(y.reg));
            else if (x.mode == Mode::An && y.mode == Mode::Dn) out.w(0xc188u | uint32_t(y.reg) << 9 | uint32_t(x.reg));
            else throw AsmError{"exg: registers"};
            return out;
        }
        if (mn == "trap") {
            need(s, 1);
            out.w(0x4e40u | (uint32_t(eval(*s.ops[0].e, pc, sizing).v) & 15));
            return out;
        }
        throw AsmError{"unknown instruction " + mn};
    }

    // ---- Layout and output ----

    static bool aligns(const Stmt& s) { return s.kind == Stmt::Insn || s.kind == Stmt::DcW || s.kind == Stmt::DcL || s.kind == Stmt::Even; }
    static bool isRelaxed(const Stmt& s) {
        if (s.kind != Stmt::Insn || s.size != 0) return false;
        const std::string& m = s.mn;
        return m == "bra" || m == "bsr" || (m.size() == 3 && m[0] == 'b' && condOf(m.substr(1)) >= 2);
    }

    // The data of a dc/ds statement.
    Out data(Stmt& s, uint32_t pc, bool sizing) {
        Out out;
        if (s.kind == Stmt::DsB) {
            const Val n = eval(*s.data[0], pc, sizing);
            if (n.label || n.v < 0) throw AsmError{"bad ds.b size"};
            out.b.assign(size_t(n.v), 0);
            return out;
        }
        for (const ExprP& e : s.data) {
            const int64_t v = eval(*e, pc, sizing).v;
            if (s.kind == Stmt::DcB) out.b.push_back(uint8_t(v));
            else if (s.kind == Stmt::DcW) out.w(uint32_t(v) & 0xffff);
            else out.l(uint32_t(v));
        }
        return out;
    }

    // Addresses: each statement's from the sizes of the ones before; a label takes the address of the next statement
    // that aligns, as GNU as moves a label to the aligned address of the instruction that follows it.
    void place(bool sizing) {
        uint32_t pc = 0;
        std::vector<size_t> pending;
        for (size_t k = 0; k < stmts_.size(); ++k) {
            Stmt& s = stmts_[k];
            line_ = s.line;
            if (s.kind == Stmt::Label) {
                s.addr = pc;
                pending.push_back(k);
                continue;
            }
            if (aligns(s) && (pc & 1)) ++pc;
            for (const size_t p : pending) stmts_[p].addr = pc;
            pending.clear();
            s.addr = pc;
            if (s.kind == Stmt::Even) s.bytes = 0;
            else if (s.kind == Stmt::Insn) s.bytes = uint32_t(encode(s, pc, sizing).b.size());
            else s.bytes = uint32_t(data(s, pc, sizing).b.size());
            pc += s.bytes;
        }
        for (const size_t p : pending) stmts_[p].addr = pc;
    }

    void layout() {
        place(true);
        laidOut_ = true;
        for (int pass = 0; pass < 100; ++pass) {
            place(true);
            bool grown = false;
            for (Stmt& s : stmts_)
                if (isRelaxed(s) && s.shortBranch) {
                    line_ = s.line;
                    const int64_t d = eval(*s.ops.at(0).e, s.addr, true).v - int64_t(s.addr + 2);
                    if (d < -128 || d > 127 || d == 0) {
                        s.shortBranch = false;
                        grown = true;
                    }
                }
            if (!grown) return;
        }
        throw AsmError{"the branches do not settle"};
    }

    std::vector<uint8_t> emit() {
        place(true);
        std::vector<uint8_t> out;
        for (Stmt& s : stmts_) {
            line_ = s.line;
            if (s.kind == Stmt::Label) continue;
            if (aligns(s) && (out.size() & 1)) out.push_back(0);
            if (out.size() != s.addr) throw AsmError{"internal: the layout moved"};
            if (s.kind == Stmt::Even) continue;
            const Out o = s.kind == Stmt::Insn ? encode(s, s.addr, false) : data(s, s.addr, false);
            if (o.b.size() != s.bytes) throw AsmError{"internal: a statement changed its size"};
            out.insert(out.end(), o.b.begin(), o.b.end());
        }
        line_ = 0;
        return out;
    }

    std::map<std::string, int32_t> overrides_;
    std::map<std::string, bool> overridden_;
    std::map<std::string, Symbol> syms_;
    std::vector<Stmt> stmts_;
    std::vector<Cond> conds_;
    int line_ = 0;
    bool laidOut_ = false;
};

}  // namespace

Asm68kResult assemble68k(std::string_view source, std::span<const std::pair<std::string, int32_t>> equs) {
    return Assembler(equs).run(source);
}

}  // namespace stym::ymio
