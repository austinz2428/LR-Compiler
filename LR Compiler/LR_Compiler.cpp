// Command line program. With no arguments it shows a menu of the languages in
// the grammars folder; see usage() for the rest.
#include <algorithm>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <sstream>
#include <string>
#include <vector>

#include "lr.hpp"

namespace fs = std::filesystem;
using std::cout;
using std::string;

const string LINE1 = "====================================\n";
const string LINE2 = "------------------------------------\n";
const string AUTHORS = "Everette & Abraham";

struct Language {
    string name, example, grammar;
};

// Reads a grammar file. "# name:" and "# try:" lines give its title and a sample.
bool readLanguage(const fs::path& path, Language& language) {
    std::ifstream file(path, std::ios::binary);
    if (!file) return false;
    std::stringstream text;
    text << file.rdbuf();
    language.grammar = text.str();
    language.name = path.stem().string();
    string line;
    while (std::getline(text, line)) {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        if (line.rfind("# name: ", 0) == 0) language.name = line.substr(8);
        if (line.rfind("# try: ", 0) == 0) language.example = line.substr(7);
    }
    return true;
}

std::vector<Language> loadLanguages(const fs::path& program) {
    std::error_code error;
    for (const fs::path& folder : {fs::path("grammars"), fs::absolute(program, error).parent_path() / "grammars"}) {
        std::vector<fs::path> files;
        for (const auto& entry : fs::directory_iterator(folder, error))
            if (entry.path().extension() == ".txt") files.push_back(entry.path());
        std::sort(files.begin(), files.end());
        std::vector<Language> languages;
        for (const auto& file : files) {
            Language language;
            if (readLanguage(file, language)) languages.push_back(language);
        }
        if (!languages.empty()) return languages;
    }
    return {};
}

void printTable(const lr::Table& table) {
    cout << "\nRules\n" << LINE2;
    for (size_t r = 1; r < table.rules.size(); ++r) cout << std::setw(3) << r << "  " << table.ruleText(int(r)) << "\n";

    std::vector<int> columns;
    for (bool terminals : {true, false})
        for (size_t s = 0; s < table.symbols.size(); ++s)
            if (table.isTerminal[s] == terminals && int(s) != table.rules[0].left) columns.push_back(int(s));

    cout << "\nTable (sN: shift, go to state N.  rN: reduce by rule N)\n" << LINE2 << "    ";
    for (int s : columns) cout << std::setw(int(std::max<size_t>(4, table.symbols[s].size())) + 1) << table.symbols[s];
    cout << "\n";
    for (size_t i = 0; i < table.states.size(); ++i) {
        const lr::State& state = table.states[i];
        cout << std::setw(4) << i;
        for (int s : columns) {
            string cell;
            if (state.actions.count(s)) cell = table.actionText(state.actions.at(s));
            if (state.gotos.count(s)) cell = std::to_string(state.gotos.at(s));
            cout << std::setw(int(std::max<size_t>(4, table.symbols[s].size())) + 1) << (cell.empty() ? "." : cell);
        }
        cout << "\n";
    }
    for (const lr::Conflict& c : table.conflicts) {
        cout << "Conflict in state " << c.state << " on " << table.symbols[c.symbol] << ":";
        for (size_t i = 0; i < c.choices.size(); ++i) cout << (i ? " or " : " ") << table.actionText(c.choices[i]);
        cout << ". Using " << table.actionText(c.choices[0]) << ".\n";
    }
}

void printSteps(const lr::Table& table, const lr::Parse& parse) {
    int count = 0;
    for (const lr::Step& step : parse.steps) {
        const string& symbol = table.symbols[parse.tokens[step.position].symbol];
        cout << LINE2 << ++count << ". [" << step.state << "," << symbol << "] = ";
        switch (step.action.kind) {
            case lr::Action::Shift: cout << table.actionText(step.action) << "  shift " << parse.tokens[step.position].text; break;
            case lr::Action::Reduce: cout << table.actionText(step.action) << "  reduce by " << table.ruleText(step.action.target); break;
            case lr::Action::Accept: cout << "acc  accept"; break;
            default: cout << "nothing"; break;
        }
        cout << "\n   stack: " << step.stack[0];
        for (size_t i = 0; i < step.stackNodes.size(); ++i) cout << " " << table.symbols[parse.nodes[step.stackNodes[i]].symbol] << " " << step.stack[i + 1];
        cout << "\n";
    }
    if (!parse.steps.empty()) cout << LINE2;
}

// Prints the program's output. False if it stopped with an error.
bool execute(lr::Program& program) {
    lr::run(program);
    for (const string& line : program.output) cout << line << "\n";
    if (!program.error.empty()) cout << program.error << "\n";
    return program.error.empty();
}

enum class Show { Steps, Result, OutputOnly };

bool compile(const lr::Table& table, const string& input, Show show) {
    lr::Parse parse = lr::parse(table, input);
    if (show == Show::Steps) printSteps(table, parse);
    if (parse.accepted) {
        lr::Program program = lr::compile(table, parse);
        if (show == Show::OutputOnly) return execute(program);
        cout << "\n" << lr::treeText(table, parse) << "\nYour string compiled!\n";
        if (!lr::hasCode(table)) return true;
        cout << "\nCode\n" << LINE2;
        for (size_t i = 0; i < program.code.size(); ++i) cout << std::setw(4) << i << "  " << program.code[i].name << " " << program.code[i].argument << "\n";
        cout << "\nOutput\n" << LINE2;
        return execute(program);
    }
    // Show only the line with the mistake, since a program can have many.
    size_t column = size_t(std::max(0, parse.errorColumn));
    size_t start = column ? input.rfind('\n', column - 1) : string::npos;
    start = start == string::npos ? 0 : start + 1;
    string line = input.substr(start, input.find('\n', start) - start);
    if (input.find('\n') != string::npos) cout << "\nLine " << 1 + std::count(input.begin(), input.begin() + start, '\n') << ":";
    cout << "\n  " << line << "\n  " << string(column - start, ' ') << "^\n" << parse.error;
    for (size_t i = 0; i < parse.expected.size(); ++i) cout << (i ? ", " : " Expected: ") << parse.expected[i];
    cout << "\nYour string was rejected\n";
    return false;
}

bool ask(const string& question, string& answer) {
    cout << question << std::flush;
    if (!std::getline(std::cin, answer)) return false;
    while (!answer.empty() && (answer.back() == '\r' || answer.back() == ' ')) answer.pop_back();
    return true;
}

int menu(const std::vector<Language>& languages) {
    cout << LINE1 << "This is a compiler using the LR method\nDesigned by: " << AUTHORS << "\n" << LINE1;
    string answer;
    while (true) {
        cout << "\nChoose a language\n\n";
        for (size_t i = 0; i < languages.size(); ++i) cout << i + 1 << " : " << languages[i].name << "\n";
        if (!ask("0 : EXIT\n\n> ", answer) || answer == "0") break;
        size_t choice = 0;
        while (choice < languages.size() && answer != std::to_string(choice + 1)) ++choice;
        if (choice == languages.size()) { cout << "Type a number from the list.\n"; continue; }

        const Language& language = languages[choice];
        lr::Table table = lr::buildTable(language.grammar);
        if (!table.error.empty()) {
            cout << language.name << ", line " << table.errorLine << ": " << table.error << "\n";
            continue;
        }
        printTable(table);
        cout << "\nEnter a string to compile, or nothing to go back.";
        if (!language.example.empty()) cout << "\nFor example: " << language.example;
        cout << "\n";
        while (ask("\n> ", answer) && !answer.empty()) compile(table, answer, Show::Steps);
    }
    cout << "Good Bye :)\n";
    return 0;
}

int usage(int code) {
    cout << "LR_Compiler                              choose from the languages in grammars/\n"
            "LR_Compiler <grammar.txt>                print the rules and table\n"
            "LR_Compiler <grammar.txt> \"<string>\"     compile a string, showing each step\n"
            "LR_Compiler <grammar.txt> \"<string>\" -q  leave out the steps\n"
            "LR_Compiler <grammar.txt> \"<string>\" -r  only run it, printing the output\n"
            "Use -f <file> in place of the string to compile a file.\n";
    return code;
}

int main(int argc, char** argv) {
    std::vector<string> args(argv + 1, argv + argc);
    Show show = Show::Steps;
    bool fromFile = false;
    for (auto arg = args.begin(); arg != args.end();) {
        if (*arg == "-q") show = Show::Result;
        else if (*arg == "-r") show = Show::OutputOnly;
        else if (*arg == "-f") fromFile = true;
        else { ++arg; continue; }
        arg = args.erase(arg);
    }

    if (args.empty()) {
        std::vector<Language> languages = loadLanguages(argv[0]);
        if (languages.empty()) {
            cout << "No grammars were found. Keep the grammars folder next to this program.\n";
            return 2;
        }
        return menu(languages);
    }
    if (args.size() > 2 || args[0] == "-h" || args[0] == "--help") return usage(args.size() > 2 ? 2 : 0);

    Language language;
    if (!readLanguage(args[0], language)) {
        cout << "Could not open " << args[0] << "\n";
        return 2;
    }
    lr::Table table = lr::buildTable(language.grammar);
    if (!table.error.empty()) {
        cout << args[0] << ", line " << table.errorLine << ": " << table.error << "\n";
        return 2;
    }
    if (args.size() == 1) { printTable(table); return 0; }
    if (show == Show::OutputOnly && !lr::hasCode(table)) {
        cout << language.name << " has nothing to run. Add => and some code to its rules.\n";
        return 2;
    }
    string input = args[1];
    if (fromFile) {
        std::ifstream file(args[1], std::ios::binary);
        if (!file) { cout << "Could not open " << args[1] << "\n"; return 2; }
        std::stringstream text;
        text << file.rdbuf();
        input = text.str();
        input.erase(std::remove(input.begin(), input.end(), '\r'), input.end());
    }
    return compile(table, input, show) ? 0 : 1;
}
