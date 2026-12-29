// The functions the web page calls. Same engine as the command line program.
#include <cstdlib>

#include "../../lr.hpp"

static lr::Table table;
static std::string answer;

extern "C" {
__attribute__((export_name("allocate"))) char* allocate(int size) { return static_cast<char*>(std::malloc(size)); }
__attribute__((export_name("release"))) void release(char* p) { std::free(p); }

__attribute__((export_name("build"))) const char* build(const char* grammar) {
    table = lr::buildTable(grammar);
    answer = lr::toJson(table);
    return answer.c_str();
}

// Call only after build() succeeded.
__attribute__((export_name("run"))) const char* run(const char* input) {
    lr::Parse parse = lr::parse(table, input);
    lr::Program program = lr::compile(table, parse);
    lr::run(program);
    answer = lr::toJson(table, parse, program);
    return answer.c_str();
}
}
