#include "lr.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <deque>

namespace lr {
namespace {

using std::set;
using std::string;
using std::vector;

const size_t MAX_STATES = 600;
const size_t MAX_STEPS = 100000;
const size_t MAX_RECORDED = 2000000;  // total stack entries kept across all steps

bool isSpace(char c) { return c == ' ' || c == '\t' || c == '\r' || c == '\n'; }
bool isDigit(char c) { return c >= '0' && c <= '9'; }
bool isLetter(char c) { return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c == '_'; }

// ── Reading the grammar ─────────────────────────────────────────────────────

struct Word {
    string text;
    bool quoted;
};

// Splits "E -> E '+' T" on spaces. Quotes allow symbols such as '|'.
bool splitWords(const string& line, vector<Word>& words) {
    for (size_t i = 0; i < line.size();) {
        if (isSpace(line[i])) { ++i; continue; }
        if (line[i] == '\'') {
            size_t close = line.find('\'', i + 1);
            if (close == string::npos || close == i + 1) return false;
            words.push_back({line.substr(i + 1, close - i - 1), true});
            i = close + 1;
            continue;
        }
        size_t start = i;
        while (i < line.size() && !isSpace(line[i])) ++i;
        words.push_back({line.substr(start, i - start), false});
    }
    return true;
}

Table failed(int line, const string& message) {
    Table table;
    table.error = message;
    table.errorLine = line;
    return table;
}

// Instructions, and whether each needs something after it.
enum class Needs { Nothing, Value, Name, Label };
const std::map<string, Needs> INSTRUCTIONS = {
    {"push", Needs::Value}, {"load", Needs::Name}, {"store", Needs::Name},
    {"add", Needs::Nothing}, {"subtract", Needs::Nothing}, {"multiply", Needs::Nothing},
    {"divide", Needs::Nothing}, {"power", Needs::Nothing}, {"negate", Needs::Nothing},
    {"less", Needs::Nothing}, {"equal", Needs::Nothing}, {"print", Needs::Nothing},
    {"jump", Needs::Label}, {"jumpzero", Needs::Label},
};

bool isNumber(const string& text) {
    char* end = nullptr;
    double value = std::strtod(text.c_str(), &end);
    return !text.empty() && *end == '\0' && std::isfinite(value);
}

// Reads the words after "=>" into rule.code. Returns what is wrong, if anything.
string readCode(const Table& table, const vector<string>& words, Rule& rule) {
    set<string> labels, jumps;
    // "$2" as an index into the rule, or -1.
    auto child = [&](const string& word) {
        if (word.size() < 2 || word.size() > 4 || word[0] != '$' || !std::all_of(word.begin() + 1, word.end(), isDigit)) return -1;
        int n = std::atoi(word.c_str() + 1);
        return n >= 1 && n <= int(rule.right.size()) ? n - 1 : -1;
    };
    for (size_t i = 0; i < words.size(); ++i) {
        const string& word = words[i];
        rule.codeText += (i ? " " : "") + word;
        CodePart part{};
        part.child = -1;
        if (word[0] == '$') {
            part.kind = CodePart::Child;
            part.child = child(word);
            if (part.child < 0) return word + " does not match a symbol in this rule, which has " + std::to_string(rule.right.size()) + ".";
            if (table.isTerminal[rule.right[part.child]])
                return word + " is a symbol that was read, not a rule. Use it with an instruction, like push " + word + ".";
        } else if (word.size() > 1 && word.back() == ':') {
            part.kind = CodePart::Label;
            part.name = word.substr(0, word.size() - 1);
            if (!labels.insert(part.name).second) return "The label " + word + " is used twice in one rule.";
        } else {
            auto known = INSTRUCTIONS.find(word);
            if (known == INSTRUCTIONS.end()) {
                string all;
                for (const auto& entry : INSTRUCTIONS) all += (all.empty() ? "" : ", ") + entry.first;
                return "\"" + word + "\" is not an instruction. There is: " + all + ".";
            }
            part.kind = CodePart::Instruction;
            part.name = word;
            if (known->second != Needs::Nothing) {
                if (++i == words.size()) return word + " needs something after it.";
                const string& next = words[i];
                rule.codeText += " " + next;
                if (known->second == Needs::Label) {
                    jumps.insert(next);
                    part.argument = next;
                } else if (next[0] == '$') {
                    part.child = child(next);
                    if (part.child < 0) return next + " does not match a symbol in this rule.";
                    if (!table.isTerminal[rule.right[part.child]]) return word + " needs a symbol that was read, such as num or id, but " + next + " is a rule.";
                } else {
                    if (known->second == Needs::Value && !isNumber(next)) return "push needs a number or a symbol like $1.";
                    part.argument = next;
                }
            }
        }
        rule.code.push_back(part);
    }
    for (const string& label : jumps)
        if (!labels.count(label)) return "There is no label \"" + label + ":\" to jump to in this rule.";
    return "";
}

// ── Building the table ──────────────────────────────────────────────────────

class Builder {
public:
    explicit Builder(Table& t) : table(t), nullable(t.symbols.size()), first(t.symbols.size()), byLeft(t.symbols.size()) {
        for (size_t r = 0; r < table.rules.size(); ++r) byLeft[table.rules[r].left].push_back(int(r));
        findFirstSets();
    }

    bool build() {
        // States are found breadth-first and merged when they hold the same
        // items. A state is revisited if merging gave it new lookaheads.
        std::map<set<Item>, int> known;
        vector<Items> kernels{{{{0, 0}, {table.end}}}};
        known[{{0, 0}}] = 0;
        table.states.resize(1);
        std::deque<int> queue{0};

        while (!queue.empty()) {
            int from = queue.front();
            queue.pop_front();
            Items items = closure(kernels[from]);
            table.states[from].items = items;

            vector<int> order;  // symbols after the dot, in the order they appear
            std::map<int, Items> next;
            for (const auto& entry : items) {
                const Rule& rule = table.rules[entry.first.rule];
                if (entry.first.dot == int(rule.right.size())) continue;
                int symbol = rule.right[entry.first.dot];
                if (!next.count(symbol)) order.push_back(symbol);
                next[symbol].push_back({{entry.first.rule, entry.first.dot + 1}, entry.second});
            }
            for (int symbol : order) {
                const Items& kernel = next[symbol];
                set<Item> core;
                for (const auto& entry : kernel) core.insert(entry.first);
                auto found = known.find(core);
                int to;
                if (found == known.end()) {
                    to = int(kernels.size());
                    if (kernels.size() >= MAX_STATES) return false;
                    known[core] = to;
                    kernels.push_back(kernel);
                    table.states.emplace_back();
                    queue.push_back(to);
                } else {
                    to = found->second;
                    if (mergeLookaheads(kernels[to], kernel) && std::find(queue.begin(), queue.end(), to) == queue.end())
                        queue.push_back(to);
                }
                if (table.isTerminal[symbol]) table.states[from].actions[symbol] = {Action::Shift, to};
                else table.states[from].gotos[symbol] = to;
            }
        }
        addReductions();
        return true;
    }

private:
    using Items = vector<std::pair<Item, set<int>>>;

    Table& table;
    vector<bool> nullable;
    vector<set<int>> first;
    vector<vector<int>> byLeft;

    void findFirstSets() {
        for (size_t s = 0; s < table.symbols.size(); ++s)
            if (table.isTerminal[s]) first[s].insert(int(s));
        for (bool changed = true; changed;) {
            changed = false;
            for (const Rule& rule : table.rules) {
                size_t before = first[rule.left].size();
                bool allNullable = true;
                for (int symbol : rule.right) {
                    set<int> add = first[symbol];
                    first[rule.left].insert(add.begin(), add.end());
                    if (!nullable[symbol]) { allNullable = false; break; }
                }
                if (allNullable && !nullable[rule.left]) { nullable[rule.left] = true; changed = true; }
                if (first[rule.left].size() != before) changed = true;
            }
        }
    }

    Items closure(Items items) const {
        std::map<Item, size_t> where;
        std::deque<size_t> queue;
        for (size_t i = 0; i < items.size(); ++i) { where[items[i].first] = i; queue.push_back(i); }

        while (!queue.empty()) {
            auto [item, ahead] = items[queue.front()];
            queue.pop_front();
            const Rule& rule = table.rules[item.rule];
            if (item.dot == int(rule.right.size()) || table.isTerminal[rule.right[item.dot]]) continue;

            // What can follow this nonterminal: whatever starts the rest of the rule.
            set<int> follow;
            bool restNullable = true;
            for (size_t i = item.dot + 1; i < rule.right.size() && restNullable; ++i) {
                const set<int>& starts = first[rule.right[i]];
                follow.insert(starts.begin(), starts.end());
                restNullable = nullable[rule.right[i]];
            }
            if (restNullable) follow.insert(ahead.begin(), ahead.end());

            for (int r : byLeft[rule.right[item.dot]]) {
                Item added{r, 0};
                auto found = where.find(added);
                if (found == where.end()) {
                    where[added] = items.size();
                    queue.push_back(items.size());
                    items.push_back({added, follow});
                } else {
                    set<int>& have = items[found->second].second;
                    size_t before = have.size();
                    have.insert(follow.begin(), follow.end());
                    if (have.size() != before) queue.push_back(found->second);
                }
            }
        }
        return items;
    }

    static bool mergeLookaheads(Items& into, const Items& from) {
        bool changed = false;
        for (const auto& entry : from)
            for (auto& have : into)
                if (!(have.first < entry.first) && !(entry.first < have.first)) {
                    size_t before = have.second.size();
                    have.second.insert(entry.second.begin(), entry.second.end());
                    changed |= have.second.size() != before;
                }
        return changed;
    }

    // Shifts win over reductions and earlier rules over later ones, as in yacc.
    void addReductions() {
        for (size_t s = 0; s < table.states.size(); ++s) {
            State& state = table.states[s];
            std::map<int, vector<Action>> options;
            for (const auto& action : state.actions) options[action.first].push_back(action.second);
            vector<std::pair<int, set<int>>> done;
            for (const auto& entry : state.items)
                if (entry.first.dot == int(table.rules[entry.first.rule].right.size()))
                    done.push_back({entry.first.rule, entry.second});
            std::sort(done.begin(), done.end());
            for (const auto& reduction : done)
                for (int symbol : reduction.second)
                    options[symbol].push_back(reduction.first == 0 ? Action{Action::Accept, 0} : Action{Action::Reduce, reduction.first});
            for (const auto& option : options) {
                state.actions[option.first] = option.second.front();
                if (option.second.size() > 1) table.conflicts.push_back({int(s), option.first, option.second});
            }
        }
    }
};

string quoted(const string& text) {
    static const char* hex = "0123456789abcdef";
    string out = "\"";
    for (char c : text) {
        unsigned char u = static_cast<unsigned char>(c);
        if (c == '"' || c == '\\') { out += '\\'; out += c; }
        else if (u < 0x20) { out += "\\u00"; out += hex[u >> 4]; out += hex[u & 15]; }
        else out += c;
    }
    return out + "\"";
}

template <class List, class Write>
string array(const List& list, Write write) {
    string out = "[";
    for (const auto& value : list) {
        if (out.size() > 1) out += ",";
        out += write(value);
    }
    return out + "]";
}

string number(int n) { return std::to_string(n); }

}  // namespace

Table buildTable(const string& grammar) {
    struct Alternative { string left; vector<Word> right; int line; vector<string> code; bool coded; };
    vector<Alternative> alternatives;
    string left;
    int lineNumber = 0;

    for (size_t start = 0; start <= grammar.size();) {
        size_t stop = std::min(grammar.find('\n', start), grammar.size());
        string line = grammar.substr(start, stop - start);
        start = stop + 1;
        ++lineNumber;

        vector<Word> words;
        size_t content = line.find_first_not_of(" \t\r");
        if (content == string::npos || line[content] == '#') continue;
        if (!splitWords(line, words)) return failed(lineNumber, "A quote is not closed. Write quoted symbols like '|'.");

        size_t i = 0;
        if (words.size() >= 2 && !words[1].quoted && words[1].text == "->") {
            if (words[0].quoted || words[0].text == "|") return failed(lineNumber, "The name before -> cannot be a quoted symbol.");
            if (words[0].text == "$" || words[0].text == "num" || words[0].text == "id")
                return failed(lineNumber, "\"" + words[0].text + "\" is built in, so a rule cannot define it.");
            left = words[0].text;
            i = 2;
        } else if (!words[0].quoted && words[0].text == "|" && !left.empty()) {
            i = 1;
        } else {
            return failed(lineNumber, "Write a rule as: Name -> symbols. Put spaces around the arrow.");
        }

        alternatives.push_back({left, {}, lineNumber, {}, false});
        for (; i < words.size(); ++i) {
            const Word& word = words[i];
            if (!word.quoted && word.text == "|") { alternatives.push_back({left, {}, lineNumber, {}, false}); continue; }
            if (alternatives.back().coded) { alternatives.back().code.push_back(word.text); continue; }
            if (!word.quoted && word.text == "=>") { alternatives.back().coded = true; continue; }
            if (!word.quoted && word.text == "->") return failed(lineNumber, "Only one -> is allowed on a line.");
            if (word.text == "$") return failed(lineNumber, "$ marks the end of the input, so a rule cannot use it.");
            if (!word.quoted && word.text == "empty") continue;
            if (word.quoted && std::any_of(word.text.begin(), word.text.end(), isSpace))
                return failed(lineNumber, "A symbol cannot contain spaces.");
            alternatives.back().right.push_back(word);
        }
    }
    if (alternatives.empty()) return failed(0, "The grammar has no rules yet. Start with one like: E -> E + num | num");

    // Names that appear before an arrow are nonterminals, everything else is a terminal.
    // A quoted symbol is always a terminal, even if a rule has the same name.
    Table table;
    set<string> names;
    for (const auto& a : alternatives) names.insert(a.left);
    std::map<std::pair<string, bool>, int> index;
    auto symbolIndex = [&](const string& name, bool terminal) {
        auto added = index.insert({{name, terminal}, int(table.symbols.size())});
        if (added.second) { table.symbols.push_back(name); table.isTerminal.push_back(terminal); }
        return added.first->second;
    };
    for (const auto& a : alternatives)
        for (const Word& word : a.right)
            if (word.quoted || !names.count(word.text)) symbolIndex(word.text, true);
    table.end = symbolIndex("$", true);
    int start = symbolIndex(alternatives[0].left, false);
    for (const auto& a : alternatives) symbolIndex(a.left, false);
    string added = alternatives[0].left + "'";
    while (names.count(added)) added += "'";
    table.rules.push_back({symbolIndex(added, false), {start}, {}, ""});

    set<std::pair<int, vector<int>>> seen;
    for (const auto& a : alternatives) {
        Rule rule{symbolIndex(a.left, false), {}, {}, ""};
        for (const Word& word : a.right) rule.right.push_back(symbolIndex(word.text, word.quoted || !names.count(word.text)));
        if (!seen.insert({rule.left, rule.right}).second) return failed(a.line, "This rule is written twice.");
        if (a.coded && a.code.empty()) return failed(a.line, "Write what the rule does after =>, or remove the arrow.");
        string wrong = readCode(table, a.code, rule);
        if (!wrong.empty()) return failed(a.line, wrong);
        table.rules.push_back(rule);
    }

    // Every nonterminal must be able to finish, or parsing could never complete it.
    vector<bool> finishes(table.isTerminal);
    for (bool changed = true; changed;) {
        changed = false;
        for (const Rule& rule : table.rules)
            if (!finishes[rule.left] && std::all_of(rule.right.begin(), rule.right.end(), [&](int s) { return finishes[s]; }))
                finishes[rule.left] = changed = true;
    }
    for (const auto& a : alternatives)
        if (!finishes[symbolIndex(a.left, false)])
            return failed(a.line, a.left + " can never finish. Give it a choice that does not lead back to itself.");

    if (!Builder(table).build())
        return failed(0, "This grammar needs more than " + std::to_string(MAX_STATES) + " states, which is too many to show.");
    return table;
}

string Table::ruleText(int rule, int dot) const {
    string out = symbols[rules[rule].left] + " ->";
    const vector<int>& right = rules[rule].right;
    for (size_t i = 0; i <= right.size(); ++i) {
        if (int(i) == dot) out += " .";
        if (i < right.size()) out += " " + symbols[right[i]];
    }
    return right.empty() && dot < 0 ? out + " empty" : out;
}

string Table::actionText(const Action& action) const {
    switch (action.kind) {
        case Action::Shift: return "s" + std::to_string(action.target);
        case Action::Reduce: return "r" + std::to_string(action.target);
        case Action::Accept: return "acc";
        default: return "";
    }
}

// ── Parsing ─────────────────────────────────────────────────────────────────

// Whether a symbol would really be read next. A reduce in the table is only a
// promise: merged states can reduce first and find the mistake afterwards.
static bool canFollow(const Table& table, vector<int> states, int symbol) {
    for (size_t steps = 0; steps < 10000; ++steps) {
        const auto& actions = table.states[states.back()].actions;
        auto found = actions.find(symbol);
        if (found == actions.end()) return false;
        if (found->second.kind != Action::Reduce) return true;
        const Rule& rule = table.rules[found->second.target];
        states.resize(states.size() - rule.right.size());
        states.push_back(table.states[states.back()].gotos.at(rule.left));
    }
    return false;
}

Parse parse(const Table& table, const string& input) {
    Parse result;
    auto terminal = [&](const string& name) {
        for (size_t s = 0; s < table.symbols.size(); ++s)
            if (table.isTerminal[s] && int(s) != table.end && table.symbols[s] == name) return int(s);
        return -1;
    };
    const int num = terminal("num"), id = terminal("id");

    // Split the input into tokens. The longest matching symbol wins.
    size_t at = 0;
    while (true) {
        while (at < input.size() && isSpace(input[at])) ++at;
        if (at >= input.size()) break;
        // The original program needed a "$" at the end of the string. Still accept one.
        if (input[at] == '$' && input.find_first_not_of(" \t\r\n", at + 1) == string::npos) break;

        size_t length = 0;
        int symbol = -1;
        if (isLetter(input[at])) {
            while (at + length < input.size() && (isLetter(input[at + length]) || isDigit(input[at + length]))) ++length;
            symbol = terminal(input.substr(at, length));
            if (symbol < 0 || symbol == num || symbol == id) symbol = id;
        } else {
            if (num >= 0 && isDigit(input[at])) {
                while (at + length < input.size() && isDigit(input[at + length])) ++length;
                if (at + length + 1 < input.size() && input[at + length] == '.' && isDigit(input[at + length + 1]))
                    for (++length; at + length < input.size() && isDigit(input[at + length]);) ++length;
                symbol = num;
            }
            for (size_t s = 0; s < table.symbols.size(); ++s) {
                const string& name = table.symbols[s];
                if (table.isTerminal[s] && int(s) != table.end && !isLetter(name[0]) && name.size() > length && input.compare(at, name.size(), name) == 0) {
                    length = name.size();
                    symbol = int(s);
                }
            }
            if (!length) {  // unknown: take one whole UTF-8 character
                length = 1;
                while (at + length < input.size() && (static_cast<unsigned char>(input[at + length]) & 0xC0) == 0x80) ++length;
            }
        }
        string text = input.substr(at, length);
        if (symbol < 0) {
            result.error = "\"" + text + "\" is not part of this language.";
            result.errorColumn = int(at);
            return result;
        }
        result.tokens.push_back({symbol, text, int(at)});
        at += length;
    }
    result.tokens.push_back({table.end, "$", int(at)});

    vector<int> states{0}, nodes;
    size_t position = 0, recorded = 0;
    while (true) {
        const Token& token = result.tokens[position];
        const State& state = table.states[states.back()];
        auto found = state.actions.find(token.symbol);
        Step step;
        step.state = states.back();
        step.position = int(position);
        if (found != state.actions.end()) step.action = found->second;

        if (step.action.kind == Action::Shift) {
            step.node = int(result.nodes.size());
            Node leaf;
            leaf.symbol = token.symbol;
            leaf.token = int(position++);
            result.nodes.push_back(leaf);
            nodes.push_back(step.node);
            states.push_back(step.action.target);
        } else if (step.action.kind == Action::Reduce) {
            const Rule& rule = table.rules[step.action.target];
            size_t count = rule.right.size();
            Node node;
            node.symbol = rule.left;
            node.rule = step.action.target;
            node.children.assign(nodes.end() - count, nodes.end());
            nodes.resize(nodes.size() - count);
            states.resize(states.size() - count);
            step.node = int(result.nodes.size());
            result.nodes.push_back(node);
            nodes.push_back(step.node);
            states.push_back(table.states[states.back()].gotos.at(rule.left));
        }
        step.stack = states;
        step.stackNodes = nodes;
        recorded += states.size();
        result.steps.push_back(step);

        if (step.action.kind == Action::Accept) {
            result.accepted = true;
            result.root = nodes.back();
            return result;
        }
        if (step.action.kind == Action::None) {
            for (const auto& action : state.actions)
                if (canFollow(table, states, action.first)) result.expected.push_back(action.first == table.end ? "the end" : table.symbols[action.first]);
            result.error = token.symbol == table.end ? "The input ended too soon." : "\"" + token.text + "\" cannot come here.";
            result.errorColumn = token.column;
            return result;
        }
        if (result.steps.size() >= MAX_STEPS || recorded >= MAX_RECORDED) {
            result.error = "Stopped after " + std::to_string(result.steps.size()) + " steps. The input is too long, or the grammar loops.";
            result.errorColumn = token.column;
            return result;
        }
    }
}

// ── Turning the tree into code, and running it ──────────────────────────────

bool hasCode(const Table& table) {
    return std::any_of(table.rules.begin(), table.rules.end(), [](const Rule& r) { return !r.code.empty(); });
}

Program compile(const Table& table, const Parse& parse) {
    Program program;
    if (parse.root < 0 || !hasCode(table)) return program;

    // Walks the tree with its own stack, since long strings make deep trees.
    struct Visit { int node; size_t next; std::map<string, int> labels; vector<int> jumps; };
    vector<Visit> visits;
    visits.push_back({parse.root, 0, {}, {}});
    while (!visits.empty()) {
        Visit& visit = visits.back();
        const Node& node = parse.nodes[visit.node];
        if (node.rule < 0) { visits.pop_back(); continue; }
        const vector<CodePart>& code = table.rules[node.rule].code;
        size_t at = visit.next++;

        if (code.empty()) {
            if (at < node.children.size()) visits.push_back({node.children[at], 0, {}, {}});
            else visits.pop_back();
            continue;
        }
        if (at == code.size()) {
            for (int jump : visit.jumps) {
                Instruction& instruction = program.code[jump];
                instruction.target = visit.labels.at(instruction.argument);
                instruction.argument = std::to_string(instruction.target);
            }
            visits.pop_back();
            continue;
        }
        const CodePart& part = code[at];
        if (part.kind == CodePart::Child) {
            visits.push_back({node.children[part.child], 0, {}, {}});
        } else if (part.kind == CodePart::Label) {
            visit.labels[part.name] = int(program.code.size());
        } else {
            Instruction instruction;
            instruction.name = part.name;
            instruction.node = visit.node;
            instruction.argument = part.child < 0 ? part.argument : parse.tokens[parse.nodes[node.children[part.child]].token].text;
            if (INSTRUCTIONS.at(part.name) == Needs::Label) visit.jumps.push_back(int(program.code.size()));
            program.code.push_back(instruction);
        }
    }
    return program;
}

void run(Program& program) {
    const size_t MOST_STEPS = 5000000, MOST_LINES = 1000, MOST_VALUES = 100000;
    vector<double> stack;
    std::map<string, double> variables;
    auto print = [&](double value) {
        char text[40];
        std::snprintf(text, sizeof text, "%.12g", value == 0 ? 0.0 : value);
        program.output.push_back(text);
    };
    auto pop = [&] { double value = stack.back(); stack.pop_back(); return value; };

    size_t at = 0;
    for (size_t steps = 0; at < program.code.size(); ++steps) {
        const Instruction& now = program.code[at];
        const string& name = now.name;
        auto stop = [&](const string& why) { program.error = why; };
        if (steps == MOST_STEPS) return stop("Stopped after 5 million instructions. The program may never end.");
        if (stack.size() > MOST_VALUES) return stop("Stopped because the stack kept growing.");
        ++at;

        size_t needed = name == "push" || name == "load" || name == "jump" ? 0
                      : name == "store" || name == "negate" || name == "print" || name == "jumpzero" ? 1 : 2;
        if (stack.size() < needed)
            return stop("Instruction " + std::to_string(at - 1) + ", " + name + ", needs " + (needed == 1 ? "a value" : "two values") + " but the stack has " + std::to_string(stack.size()) + ". Check the code after => in the rules.");

        if (name == "push") {
            if (!isNumber(now.argument)) return stop("\"" + now.argument + "\" is not a number, so it cannot be pushed.");
            stack.push_back(std::strtod(now.argument.c_str(), nullptr));
        } else if (name == "load") {
            auto found = variables.find(now.argument);
            if (found == variables.end()) return stop("\"" + now.argument + "\" was used before it was given a value.");
            stack.push_back(found->second);
        } else if (name == "store") {
            variables[now.argument] = pop();
        } else if (name == "print") {
            if (program.output.size() == MOST_LINES) return stop("Stopped after printing 1000 lines.");
            print(pop());
        } else if (name == "jump") {
            at = size_t(now.target);
        } else if (name == "jumpzero") {
            if (pop() == 0) at = size_t(now.target);
        } else if (name == "negate") {
            stack.back() = -stack.back();
        } else {
            double b = pop(), a = pop(), value = 0;
            if (name == "add") value = a + b;
            else if (name == "subtract") value = a - b;
            else if (name == "multiply") value = a * b;
            else if (name == "power") value = std::pow(a, b);
            else if (name == "less") value = a < b;
            else if (name == "equal") value = a == b;
            else if (b == 0) return stop("Division by zero.");
            else value = a / b;
            if (!std::isfinite(value)) return stop(std::isnan(value) ? "That has no real answer." : "The number got too large.");
            stack.push_back(value);
        }
    }
    // What is left is the answer, as in a calculator.
    if (!stack.empty()) print(stack.back());
}

string treeText(const Table& table, const Parse& parse) {
    if (parse.root < 0) return "";
    struct Entry { int node; string prefix; bool last, top; };
    vector<Entry> todo{{parse.root, "", true, true}};
    string out;
    while (!todo.empty()) {
        Entry e = todo.back();
        todo.pop_back();
        const Node& node = parse.nodes[e.node];
        const string& name = table.symbols[node.symbol];
        out += e.prefix + (e.top ? "" : e.last ? "`- " : "|- ") + name;
        if (node.token >= 0 && parse.tokens[node.token].text != name) out += " " + parse.tokens[node.token].text;
        if (node.rule >= 0 && node.children.empty()) out += " (empty)";
        out += "\n";
        string prefix = e.prefix + (e.top ? "" : e.last ? "   " : "|  ");
        for (size_t i = node.children.size(); i-- > 0;)
            todo.push_back({node.children[i], prefix, i + 1 == node.children.size(), false});
    }
    return out;
}

// ── JSON for the visualizer ─────────────────────────────────────────────────

string toJson(const Table& t) {
    if (!t.error.empty()) return "{\"error\":" + quoted(t.error) + ",\"line\":" + number(t.errorLine) + "}";
    auto action = [&](const Action& a) { return quoted(t.actionText(a)); };
    vector<int> terminals, nonterminals;
    for (size_t s = 0; s < t.symbols.size(); ++s) {
        if (t.isTerminal[s]) terminals.push_back(int(s));
        else if (int(s) != t.rules[0].left) nonterminals.push_back(int(s));
    }
    string out = "{\"symbols\":" + array(t.symbols, quoted);
    out += ",\"terminals\":" + array(terminals, number) + ",\"nonterminals\":" + array(nonterminals, number);
    out += ",\"end\":" + number(t.end);
    out += ",\"rules\":" + array(t.rules, [&](const Rule& r) { return "{\"left\":" + number(r.left) + ",\"right\":" + array(r.right, number) + ",\"code\":" + quoted(r.codeText) + "}"; });
    out += ",\"states\":" + array(t.states, [&](const State& s) {
        string cells;
        for (const auto& a : s.actions) cells += (cells.empty() ? "" : ",") + quoted(number(a.first)) + ":" + action(a.second);
        for (const auto& g : s.gotos) cells += (cells.empty() ? "" : ",") + quoted(number(g.first)) + ":" + quoted(number(g.second));
        return "{\"cells\":{" + cells + "},\"items\":" + array(s.items, [&](const std::pair<Item, set<int>>& i) {
            return "[" + number(i.first.rule) + "," + number(i.first.dot) + "," + array(i.second, number) + "]";
        }) + "}";
    });
    out += ",\"conflicts\":" + array(t.conflicts, [&](const Conflict& c) {
        return "{\"state\":" + number(c.state) + ",\"symbol\":" + number(c.symbol) + ",\"choices\":" + array(c.choices, action) + "}";
    });
    return out + "}";
}

string toJson(const Table& t, const Parse& p, const Program& program) {
    string out = string("{\"accepted\":") + (p.accepted ? "true" : "false") + ",\"error\":" + quoted(p.error);
    out += ",\"expected\":" + array(p.expected, quoted) + ",\"column\":" + number(p.errorColumn);
    out += ",\"tokens\":" + array(p.tokens, [](const Token& k) { return "{\"symbol\":" + number(k.symbol) + ",\"text\":" + quoted(k.text) + "}"; });
    out += ",\"nodes\":" + array(p.nodes, [](const Node& n) {
        return "{\"symbol\":" + number(n.symbol) + ",\"rule\":" + number(n.rule) + ",\"token\":" + number(n.token) + ",\"children\":" + array(n.children, number) + "}";
    });
    out += ",\"steps\":" + array(p.steps, [&](const Step& s) {
        return "{\"action\":" + quoted(t.actionText(s.action)) + ",\"state\":" + number(s.state) + ",\"position\":" + number(s.position) +
               ",\"node\":" + number(s.node) + ",\"stack\":" + array(s.stack, number) + ",\"nodes\":" + array(s.stackNodes, number) + "}";
    });
    out += ",\"code\":" + array(program.code, [](const Instruction& i) {
        return "[" + quoted(i.name) + "," + quoted(i.argument) + "," + number(i.node) + "]";
    });
    out += ",\"output\":" + array(program.output, quoted) + ",\"runError\":" + quoted(program.error);
    return out + "}";
}

}  // namespace lr
