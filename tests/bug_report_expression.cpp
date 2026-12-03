#include "app/expression_evaluator.h"
#include "diagnostics/print.h"
#include <wx/init.h>
#include <string_view>

namespace {
const char* NonterminatingExpression(std::string_view mode) {
    if (mode == "stringify") return "({toString(){while(true){}}})";
    if (mode == "exception") return "throw {get message(){while(true){}},stack:''}";
    return "(()=>{while(true){}})()";
}
int CheckTimeout(std::string_view mode) {
    const char* expression = NonterminatingExpression(mode);
    const auto scope = mode == "exception" ? ExpressionScope::Global : ExpressionScope::Math;
    if (const auto result = EvaluateExpression(wxString::FromUTF8(expression), 4096, scope);
        !result.text.empty() || result.error != "Expression evaluation timed out.") {
        DiagnosticPrint::Print(stderr, "FAIL: nonterminating expression must return the explicit timeout\n");
        return 1;
    }
    if (const auto normal = EvaluateExpression("1+2", 4096, ExpressionScope::Math);
        normal.text != "3" || !normal.error.empty()) {
        DiagnosticPrint::Print(stderr, "FAIL: a fresh expression must work after interruption\n");
        return 1;
    }
    return 0;
}
} // namespace

int main(int argc, char** argv) {
    if (wxInitializer initialized; initialized.IsOk()) return CheckTimeout(argc > 1 ? argv[1] : "eval");
    return 2;
}
