// Tessera - the maths of Java mob models (OptiFine CEM expressions) and their Molang form.
#pragma once

#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace tessera::entity {

struct Expr {
    enum class Kind { Number, Name, Unary, Binary, Call } kind = Kind::Number;
    double                             number = 0;
    std::string                        text; // name, operator or function
    std::vector<std::unique_ptr<Expr>> args;
};
using Names = std::function<std::string(std::string const&)>;

// Throws std::runtime_error when the text is not an expression.
std::unique_ptr<Expr> parseExpr(std::string const& text);
// child: what is_child is here (1, 0), or nothing when it is asked of the game. Branches that
// can then never be taken are left out.
std::string toMolang(Expr const& e, Names const& names, std::optional<double> child);
std::string number(double v);

} // namespace tessera::entity
