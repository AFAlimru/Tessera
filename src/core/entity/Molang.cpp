#include "core/entity/Molang.h"

#include <cctype>
#include <cmath>
#include <cstdio>
#include <stdexcept>
#include <string_view>

namespace tessera::entity {
namespace {

constexpr char const* kToDegrees = "57.29577951";
constexpr char const* kToRadians = "0.01745329";

int precedence(std::string const& op) {
    if (op == "||") return 1;
    if (op == "&&") return 2;
    if (op == "==" || op == "!=") return 3;
    if (op == "<" || op == ">" || op == "<=" || op == ">=") return 4;
    if (op == "+" || op == "-") return 5;
    if (op == "*" || op == "/" || op == "%") return 6;
    return 0;
}

class Parser {
public:
    explicit Parser(std::string const& s) : mText(s) { next(); }
    std::unique_ptr<Expr> all() {
        auto e = binary(0);
        if (mKind != End) fail("unexpected " + mToken);
        return e;
    }

private:
    enum Kind { End, Number, Name, Op } mKind = End;
    std::string const& mText;
    std::string        mToken;
    size_t             mAt    = 0;
    int                mDepth = 0;

    [[noreturn]] static void fail(std::string const& why) { throw std::runtime_error(why); }
    static bool word(char c) { return std::isalnum(static_cast<unsigned char>(c)) || c == '_'; }

    void next() {
        while (mAt < mText.size() && std::isspace(static_cast<unsigned char>(mText[mAt]))) ++mAt;
        mToken.clear();
        if (mAt >= mText.size()) {
            mKind = End;
            return;
        }
        char const   c     = mText[mAt];
        size_t const start = mAt;
        auto digit = [&](size_t i) { return i < mText.size() && std::isdigit(static_cast<unsigned char>(mText[i])); };
        if (digit(mAt) || (c == '.' && digit(mAt + 1))) {
            while (digit(mAt)) ++mAt;
            if (mAt < mText.size() && mText[mAt] == '.') ++mAt;
            while (digit(mAt)) ++mAt;
            if (mAt < mText.size() && (mText[mAt] == 'e' || mText[mAt] == 'E')) {
                size_t e = mAt + 1;
                if (e < mText.size() && (mText[e] == '+' || mText[e] == '-')) ++e;
                if (digit(e)) {
                    mAt = e;
                    while (digit(mAt)) ++mAt;
                }
            }
            mKind = Number;
        } else if (word(c)) {
            while (mAt < mText.size() && (word(mText[mAt]) || ((mText[mAt] == '.' || mText[mAt] == ':') && mAt + 1 < mText.size() && word(mText[mAt + 1])))) ++mAt;
            mKind = Name;
        } else {
            static constexpr std::string_view two[] = {"&&", "||", "==", "!=", "<=", ">="};
            mKind = Op;
            mAt += 1;
            for (auto t : two)
                if (std::string_view(mText).substr(start, 2) == t) mAt = start + 2;
            if (mAt == start + 1 && std::string_view("-+*/%()<>!,").find(c) == std::string_view::npos) fail(std::string("bad character ") + c);
        }
        mToken = mText.substr(start, mAt - start);
    }
    bool op(char const* t) const { return mKind == Op && mToken == t; }

    std::unique_ptr<Expr> binary(int above) {
        if (++mDepth > 200) fail("too deep");
        auto left = unary();
        while (mKind == Op && precedence(mToken) > above) {
            auto e  = std::make_unique<Expr>();
            e->kind = Expr::Kind::Binary;
            e->text = mToken;
            next();
            e->args.push_back(std::move(left));
            e->args.push_back(binary(precedence(e->text)));
            left = std::move(e);
        }
        --mDepth;
        return left;
    }
    std::unique_ptr<Expr> unary() {
        if (op("+")) {
            next();
            return unary();
        }
        auto e = std::make_unique<Expr>();
        if (op("-") || op("!")) {
            if (++mDepth > 200) fail("too deep");
            e->kind = Expr::Kind::Unary;
            e->text = mToken;
            next();
            e->args.push_back(unary());
            --mDepth;
            return e;
        }
        if (mKind == Number) {
            e->number = std::stod(mToken);
            next();
            return e;
        }
        if (op("(")) {
            next();
            e = binary(0);
            if (!op(")")) fail("missing )");
            next();
            return e;
        }
        if (mKind != Name) fail(mKind == End ? "ends early" : "unexpected " + mToken);
        e->kind = Expr::Kind::Name;
        e->text = mToken;
        next();
        if (op("(")) {
            e->kind = Expr::Kind::Call;
            next();
            while (!op(")")) {
                if (mKind == End) fail("missing )");
                e->args.push_back(binary(0));
                if (op(",")) next();
            }
            next();
        }
        return e;
    }
};

// The value of an expression that is the same in every frame, when it is one.
std::optional<double> constant(Expr const& e, std::optional<double> child) {
    switch (e.kind) {
    case Expr::Kind::Number: return e.number;
    case Expr::Kind::Name:
        if (e.text == "is_child") return child;
        if (e.text == "true") return 1.0;
        if (e.text == "false") return 0.0;
        return std::nullopt;
    case Expr::Kind::Unary:
        if (auto v = constant(*e.args[0], child)) return e.text == "-" ? -*v : double(*v == 0);
        return std::nullopt;
    case Expr::Kind::Binary: {
        auto const a = constant(*e.args[0], child), b = constant(*e.args[1], child);
        if (e.text == "&&" && ((a && *a == 0) || (b && *b == 0))) return 0.0;
        if (e.text == "||" && ((a && *a != 0) || (b && *b != 0))) return 1.0;
        if (!a || !b) return std::nullopt;
        if (e.text == "&&" || e.text == "||") return e.text == "&&" ? 1.0 : 0.0;
        if (e.text == "+") return *a + *b;
        if (e.text == "-") return *a - *b;
        if (e.text == "*") return *a * *b;
        if (e.text == "/" && *b != 0) return *a / *b;
        if (e.text == "==") return double(*a == *b);
        if (e.text == "!=") return double(*a != *b);
        return std::nullopt;
    }
    default: return std::nullopt;
    }
}

struct Writer {
    Names const&          names;
    std::optional<double> child;

    std::string operator()(Expr const& e) const {
        if (e.kind != Expr::Kind::Number)
            if (auto v = constant(e, child); v && std::isfinite(*v)) return *v < 0 ? "(" + number(*v) + ")" : number(*v);
        switch (e.kind) {
        case Expr::Kind::Number: return number(e.number);
        case Expr::Kind::Name: return names(e.text);
        case Expr::Kind::Unary: return "(" + e.text + (*this)(*e.args[0]) + ")";
        case Expr::Kind::Binary:
            if (e.text == "%") return "math.mod(" + (*this)(*e.args[0]) + "," + (*this)(*e.args[1]) + ")";
            return "(" + (*this)(*e.args[0]) + e.text + (*this)(*e.args[1]) + ")";
        case Expr::Kind::Call: return call(e);
        }
        return "0.0";
    }

    std::string degrees(Expr const& e) const { // Molang's angles are degrees
        if (e.kind == Expr::Kind::Call && e.text == "torad" && e.args.size() == 1) return (*this)(*e.args[0]);
        return "(" + (*this)(e) + "*" + kToDegrees + ")";
    }
    std::string radians(std::string const& s) const { return "(" + s + "*" + kToRadians + ")"; }

    std::string call(Expr const& e) const {
        std::string const& f = e.text;
        auto               a = [&](size_t i) { return (*this)(*e.args[i]); };
        size_t const       n = e.args.size();
        auto               need = [&](size_t least) {
            if (n < least) throw std::runtime_error("too few arguments for " + f);
        };
        if (f == "random") {
            if (!n) return "math.random(0.0,1.0)";
            if (e.args[0]->kind == Expr::Kind::Name && e.args[0]->text == "id") return names("random(id)");
            return "(math.abs(math.mod(math.sin(" + a(0) + "*4096.7)*437.5,1.0)))";
        }
        need(1);
        if (f == "sin" || f == "cos") return "math." + f + "(" + degrees(*e.args[0]) + ")";
        if (f == "asin" || f == "acos" || f == "atan") return radians("math." + f + "(" + a(0) + ")");
        if (f == "torad") return radians(a(0));
        if (f == "todeg") return "(" + a(0) + "*" + kToDegrees + ")";
        if (f == "tan") return "(math.sin(" + degrees(*e.args[0]) + ")/math.cos(" + degrees(*e.args[0]) + "))";
        if (f == "log") return "math.ln(" + a(0) + ")";
        if (f == "abs" || f == "sqrt" || f == "exp" || f == "floor" || f == "ceil" || f == "round") return "math." + f + "(" + a(0) + ")";
        if (f == "signum") return "((" + a(0) + ">0.0)-(" + a(0) + "<0.0))";
        if (f == "frac") return "(" + a(0) + "-math.floor(" + a(0) + "))";
        if (f == "print" || f == "printb") return n > 2 ? a(2) : a(n - 1); // (id, every n frames, value)
        need(2);
        if (f == "in") {
            std::string r = "(";
            for (size_t i = 1; i < n; ++i) r += (i > 1 ? "||(" : "(") + a(0) + "==" + a(i) + ")";
            return r + ")";
        }
        if (f == "atan2") return radians("math.atan2(" + a(0) + "," + a(1) + ")");
        if (f == "fmod") return "math.mod(" + a(0) + "," + a(1) + ")";
        if (f == "pow") return "math.pow(" + a(0) + "," + a(1) + ")";
        if (f == "min" || f == "max") {
            std::string r = a(0);
            for (size_t i = 1; i < n; ++i) r = "math." + f + "(" + r + "," + a(i) + ")";
            return r;
        }
        need(3);
        if (f == "if") { // (condition, value)..., otherwise
            std::string r = a(n - 1);
            for (size_t i = (n - 1) / 2; i-- > 0;) {
                if (auto v = constant(*e.args[2 * i], child)) {
                    if (*v != 0) r = a(2 * i + 1);
                } else r = "(" + a(2 * i) + "?" + a(2 * i + 1) + ":" + r + ")";
            }
            return r;
        }
        if (f == "clamp") return "math.clamp(" + a(0) + "," + a(1) + "," + a(2) + ")";
        if (f == "lerp") return "math.lerp(" + a(1) + "," + a(2) + "," + a(0) + ")";
        if (f == "between") return "((" + a(0) + ">=" + a(1) + ")&&(" + a(0) + "<=" + a(2) + "))";
        if (f == "equals") return "(math.abs(" + a(0) + "-" + a(1) + ")<=" + a(2) + ")";
        throw std::runtime_error("unknown function " + f);
    }
};

} // namespace

std::string number(double v) {
    char b[64];
    std::snprintf(b, sizeof b, "%.6f", std::isfinite(v) ? v : 0.0);
    std::string s = b;
    while (s.ends_with('0')) s.pop_back();
    if (s.ends_with('.')) s += '0';
    return s == "-0.0" ? "0.0" : s;
}

std::unique_ptr<Expr> parseExpr(std::string const& text) { return Parser(text).all(); }

std::string toMolang(Expr const& e, Names const& names, std::optional<double> child) { return Writer{names, child}(e); }

} // namespace tessera::entity
