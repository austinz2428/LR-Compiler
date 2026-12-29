// LR parser generator: reads a grammar, works out its LALR(1) table, and
// parses strings with it, recording every shift and reduce along the way.
#pragma once

#include <map>
#include <set>
#include <string>
#include <vector>

namespace lr {

// One word of the code after "=>" in a rule.
struct CodePart {
    enum Kind { Child, Label, Instruction } kind;
    std::string name;      // the label or instruction
    int child = -1;        // which symbol "$1", "$2"... refers to, from 0
    std::string argument;  // a number or label given directly
};

struct Rule {
    int left;                    // symbol index
    std::vector<int> right;      // symbol indexes, empty for a rule that matches nothing
    std::vector<CodePart> code;  // empty: use the code of the parts, in order
    std::string codeText;
};

struct Action {
    enum Kind { None, Shift, Reduce, Accept } kind = None;
    int target = 0;  // the state to shift to, or the rule to reduce by
    bool operator==(const Action& o) const { return kind == o.kind && target == o.target; }
};

// A cell with more than one possible action. The first in `choices` was used.
struct Conflict {
    int state, symbol;
    std::vector<Action> choices;
};

struct Item {
    int rule, dot;
    bool operator<(const Item& o) const { return rule != o.rule ? rule < o.rule : dot < o.dot; }
};

struct State {
    std::vector<std::pair<Item, std::set<int>>> items;  // item, lookahead symbols
    std::map<int, Action> actions;                      // by terminal
    std::map<int, int> gotos;                           // by nonterminal
};

struct Table {
    std::string error;  // empty when the grammar was understood
    int errorLine = 0;

    std::vector<std::string> symbols;  // terminals and nonterminals
    std::vector<bool> isTerminal;
    int end = 0;                       // the "$" symbol
    std::vector<Rule> rules;           // rule 0 is the added start rule S' -> S
    std::vector<State> states;
    std::vector<Conflict> conflicts;

    std::string ruleText(int rule, int dot = -1) const;
    std::string actionText(const Action& action) const;  // "s5", "r3", "acc"
};

struct Token {
    int symbol;
    std::string text;
    int column;  // byte offset in the input
};

// A tree node. Leaves are tokens (rule -1); the rest came from reducing by a rule.
struct Node {
    int symbol, rule = -1, token = -1;
    std::vector<int> children;
};

struct Step {
    Action action;               // None on the step where the input is rejected
    int state, position;         // state and token index the action was looked up with
    int node = -1;               // node this step put on the stack
    std::vector<int> stack;      // states after the step
    std::vector<int> stackNodes; // nodes after the step, one fewer than states
};

struct Parse {
    bool accepted = false;
    std::string error;
    std::vector<std::string> expected;
    int errorColumn = -1;
    std::vector<Token> tokens;  // ends with "$"
    std::vector<Node> nodes;
    std::vector<Step> steps;
    int root = -1;
};

// The instructions an accepted string turned into, for a machine with one stack.
struct Instruction {
    std::string name, argument;
    int target = -1;  // where a jump goes
    int node = -1;    // the tree node that produced it
};

struct Program {
    std::vector<Instruction> code;
    std::vector<std::string> output;
    std::string error;
};

bool hasCode(const Table& table);  // whether any rule says what it means
Program compile(const Table& table, const Parse& parse);
void run(Program& program);  // fills in output, or error

Table buildTable(const std::string& grammar);
Parse parse(const Table& table, const std::string& input);
std::string treeText(const Table& table, const Parse& parse);
std::string toJson(const Table& table);
std::string toJson(const Table& table, const Parse& parse, const Program& program);

}  // namespace lr
