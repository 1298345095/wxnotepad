#include "app/expression_evaluator.h"
#include "diagnostics/print.h"
#include <wx/init.h>
#include <string_view>

int main(int argc, char** argv) {
    wxInitializer initialized;
    if (!initialized.IsOk()) return 2;
    const std::string_view mode = argc > 1 ? argv[1] : "eval";
    const char* expression = mode == "stringify"   ? "({toString(){while(true){}}})"
                             : mode == "exception" ? "throw {get message(){while(true){}},stack:''}"
                                                   : "(()=>{while(true){}})()";
    const auto scope = mode == "exception" ? ExpressionScope::Global : ExpressionScope::Math;
    const auto result = EvaluateExpression(wxString::FromUTF8(expression), 4096, scope);
    if (!result.text.empty() || result.error != "Expression evaluation timed out.") {
        DiagnosticPrint::Print(stderr, "FAIL: nonterminating expression must return the explicit timeout\n");
        return 1;
    }
    const auto normal = EvaluateExpression("1+2", 4096, ExpressionScope::Math);
    if (normal.text != "3" || !normal.error.empty()) {
        DiagnosticPrint::Print(stderr, "FAIL: a fresh expression must work after interruption\n");
        return 1;
    }
    return 0;
}
