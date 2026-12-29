#include <fstream>
#include <iostream>
#include <sstream>

#include "../lr.hpp"

static int failures = 0;
static void check(bool ok, const std::string& what) {
    if (!ok) { ++failures; std::cout << "FAILED: " << what << "\n"; }
}

static std::string read(const std::string& path) {
    std::ifstream file(path);
    std::stringstream text;
    text << file.rdbuf();
    return text.str();
}

static const std::vector<std::map<std::string, std::string>> HAND_TABLE = {
#include "hand_table.inc"
};

int main(int argc, char** argv) {
    const std::string folder = argc > 1 ? argv[1] : "grammars";

    // The generated table must equal the one the original authors typed in.
    lr::Table one = lr::buildTable(read(folder + "/1-language-1.txt"));
    check(one.error.empty() && one.conflicts.empty(), "Language 1 builds cleanly");
    check(one.states.size() == HAND_TABLE.size(), "same number of states as the hand-typed table");
    for (size_t s = 0; s < one.states.size() && s < HAND_TABLE.size(); ++s) {
        std::map<std::string, std::string> cells;
        for (auto& a : one.states[s].actions) cells[one.symbols[a.first]] = one.actionText(a.second);
        for (auto& g : one.states[s].gotos) cells[one.symbols[g.first]] = std::to_string(g.second);
        check(cells == HAND_TABLE[s], "state " + std::to_string(s) + " equals the hand-typed row");
    }

    struct Case { const char *file, *input; bool accepted; };
    const Case cases[] = {
        {"1-language-1.txt", "i+i*i$", true}, {"1-language-1.txt", "i+i", true}, {"1-language-1.txt", "((i))", true},
        {"1-language-1.txt", "", false}, {"1-language-1.txt", "a$", false}, {"1-language-1.txt", "i+", false},
        {"1-language-1.txt", "(i", false}, {"1-language-1.txt", "i$i", false}, {"1-language-1.txt", "\xC3\xA9", false},
        {"2-calculator.txt", "2 * (3 + 1.5) ^ 2 - 8", true}, {"2-calculator.txt", "2 ^ -3 ^ 2", true}, {"2-calculator.txt", "2 3", false},
        {"3-statements.txt", "", true}, {"3-statements.txt", "while x < 10 { x = x + 1 ; print x ; }", true}, {"3-statements.txt", "x == 1 ;", false},
        {"4-json.txt", "{ name : [ 1 , 2 , true ] , size : { } }", true}, {"4-json.txt", "[ 1 , ]", false},
        {"5-if-else.txt", "if a then if b then x else y", true},
    };
    for (const Case& c : cases) {
        lr::Table table = lr::buildTable(read(folder + "/" + c.file));
        check(table.error.empty(), std::string(c.file) + " builds: " + table.error);
        if (table.error.empty()) check(lr::parse(table, c.input).accepted == c.accepted, std::string(c.file) + ": " + c.input);
    }

    // * binds tighter than +, and - groups to the left.
    auto shape = [&](const char* input) { return lr::treeText(one, lr::parse(one, input)); };
    check(shape("i+i*i").rfind("E\n|- E\n|  `- T\n", 0) == 0, "tree of i+i*i has + at the top");
    check(shape("i-i-i").rfind("E\n|- E\n|  |- E\n", 0) == 0, "tree of i-i-i groups to the left");

    lr::Parse wrong = lr::parse(one, "i + * i");
    check(wrong.errorColumn == 4 && wrong.expected == std::vector<std::string>({"(", "i"}), "errors say where and what was expected");

    wrong = lr::parse(lr::buildTable(read(folder + "/3-statements.txt")), "print x x ;");
    check(wrong.expected == std::vector<std::string>({";", "+", "-", "*", "/"}), "only symbols that can really come next are listed");

    lr::Table dangling = lr::buildTable(read(folder + "/5-if-else.txt"));
    check(dangling.conflicts.size() == 1 && dangling.conflicts[0].choices[0].kind == lr::Action::Shift, "the else conflict is found, and shift wins");

    // LALR(1) but not SLR(1): needs real lookaheads, not just what can follow a symbol.
    check(lr::buildTable("S -> L = R | R\nL -> * R | id\nR -> L").conflicts.empty(), "pointer grammar has no conflicts");
    // LR(1) but not LALR(1): merging states causes reduce/reduce conflicts.
    check(lr::buildTable("S -> a E c | a F d | b F c | b E d\nE -> e\nF -> e").conflicts.size() == 2, "merged states report their conflicts");

    for (const char* bad : {"", "E + T", "E -> E", "E -> 'x", "E -> x | x", "num -> 1", "E -> $"})
        check(!lr::buildTable(bad).error.empty(), std::string("refuses grammar: ") + bad);
    check(lr::parse(lr::buildTable("A -> A | x"), "x").accepted, "a grammar with a loop does not hang");
    check(!lr::parse(lr::buildTable("S -> L x\nE -> empty\nL -> E L | empty"), "x").accepted, "endless empty rules are stopped");
    check(lr::parse(lr::buildTable("A -> '|' | '->' A"), "-> |").accepted, "quoted symbols");

    // Running: output, or the error when there is one.
    auto result = [](const lr::Table& table, const std::string& input) {
        lr::Program program = lr::compile(table, lr::parse(table, input));
        lr::run(program);
        std::string out;
        for (const auto& line : program.output) out += line + "|";
        return out + program.error;
    };
    lr::Table calculator = lr::buildTable(read(folder + "/2-calculator.txt"));
    lr::Table programs = lr::buildTable(read(folder + "/3-statements.txt"));
    check(calculator.conflicts.empty() && programs.conflicts.empty(), "sample languages have no conflicts");
    struct Sum { const char *input, *answer; };
    for (const Sum& s : {Sum{"2 * (3 + 1.5) ^ 2 - 8", "32.5|"}, {"10 - 3 - 2", "5|"}, {"-2 ^ 2", "-4|"}, {"2 ^ 3 ^ 2", "512|"}, {"0.1 + 0.2", "0.3|"},
                         {"1 / 0", "Division by zero."}, {"(-8) ^ 0.5", "That has no real answer."}})
        check(result(calculator, s.input) == s.answer, std::string(s.input) + " gave " + result(calculator, s.input));
    for (const Sum& s : {Sum{"n = 5 ; f = 1 ; while n > 1 { f = f * n ; n = n - 1 ; } print f ;", "120|"},
                         {"x = 3 ; if x < 2 { print 1 ; } else { if x == 3 { print 2 ; } } print 9 ;", "2|9|"},
                         {"i = 0 ; while i < 3 { j = 0 ; while j < 2 { print i * 10 + j ; j = j + 1 ; } i = i + 1 ; }", "0|1|10|11|20|21|"},
                         {"print y ;", "\"y\" was used before it was given a value."}, {"", ""},
                         {"while 1 == 1 { }", "Stopped after 5 million instructions. The program may never end."}})
        check(result(programs, s.input) == s.answer, std::string(s.input) + " gave " + result(programs, s.input));
    check(result(one, "i+i").empty(), "a language without code has no output");
    check(result(lr::buildTable("S -> x => add"), "x").find("needs two values") != std::string::npos, "code that empties the stack is caught");
    for (const char* bad : {"S -> x =>", "S -> x => fly", "S -> x => $2", "S -> x => $1", "S -> x => push", "S -> x => push cat", "S -> x => jump up", "S -> x => a: a:", "S -> T => push $1\nT -> x"})
        check(!lr::buildTable(bad).error.empty(), std::string("refuses code: ") + bad);
    std::string big = "1";
    for (int i = 0; i < 3000; ++i) big = i % 2 ? big + "+1" : big + "-1";
    lr::Parse deep = lr::parse(calculator, big);
    check(deep.accepted && result(calculator, big) == "1|", "a 3000-term sum works: " + deep.error);

    std::cout << (failures ? std::to_string(failures) + " failed\n" : "All tests passed\n");
    return failures ? 1 : 0;
}
