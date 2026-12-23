// Owner: Farooq, 242751
#pragma once

#include <string>
#include <vector>

struct Token {
    std::string text;
    bool op;
    size_t begin;
    size_t end;
};

struct Command {
    std::vector<std::string> args;

    std::string input;
    std::string output;

    bool append = false;
};

struct Pipeline {
    std::vector<Command> stages;

    bool conditional = false;
    unsigned timeout = 0;
};

struct ParsedLine {
    std::vector<Pipeline> pipelines;
    bool background = false;
};

std::string trim(const std::string& text);

std::vector<Token> tokenize(const std::string& line);

ParsedLine parse(const std::string& line);
