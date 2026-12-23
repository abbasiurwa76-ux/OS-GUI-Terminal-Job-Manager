// Owner: Farooq, 242751

#include "parser.hpp"

#include <cctype>
#include <stdexcept>

std::string trim(const std::string& text) {
    size_t first = text.find_first_not_of(" \t\r\n");

    if (first == std::string::npos)
        return "";

    size_t last = text.find_last_not_of(" \t\r\n");

    return text.substr(first, last - first + 1);
}

static bool isOperator(char c) {
    return c == '|' || c == '<' || c == '>'
        || c == ';' || c == '&';
}

std::vector<Token> tokenize(const std::string& line) {
    std::vector<Token> tokens;

    size_t i = 0;

    while (i < line.size()) {
        if (std::isspace(
                static_cast<unsigned char>(line[i]))) {
            ++i;
            continue;
        }

        if (line[i] == '#')
            break;

        size_t start = i;

        if (isOperator(line[i])) {
            std::string op(1, line[i++]);

            if (i < line.size() &&
                ((op == ">" && line[i] == '>') ||
                 (op == "&" && line[i] == '&'))) {

                op += line[i++];
            }

            tokens.push_back({op, true, start, i});
            continue;
        }

        std::string word;

        while (i < line.size() &&
               !std::isspace(
                   static_cast<unsigned char>(line[i])) &&
               !isOperator(line[i])) {

            char c = line[i++];

            if (c == '\\') {
                if (i == line.size())
                    throw std::runtime_error(
                        "Trailing backslash"
                    );

                word += line[i++];

            } else if (c == '\'' || c == '"') {
                char quote = c;
                bool closed = false;

                while (i < line.size()) {
                    char next = line[i++];

                    if (next == quote) {
                        closed = true;
                        break;
                    }

                    if (quote == '"' &&
                        next == '\\' &&
                        i < line.size()) {

                        char escaped = line[i];

                        if (escaped == '"' ||
                            escaped == '\\' ||
                            escaped == '$' ||
                            escaped == '`') {
                            word += escaped;
                            ++i;
                            continue;
                        }
                    }

                    word += next;
                }

                if (!closed)
                    throw std::runtime_error(
                        "Unclosed quote"
                    );

            } else {
                word += c;
            }
        }

        tokens.push_back({word, false, start, i});
    }

    return tokens;
}

ParsedLine parse(const std::string& line) {
    auto tokens = tokenize(line);

    ParsedLine result;

    if (tokens.empty())
        return result;

    if (tokens.back().op &&
        tokens.back().text == "&") {

        result.background = true;
        tokens.pop_back();
    }

    if (tokens.empty())
        throw std::runtime_error("Missing command");

    Pipeline pipeline;
    Command command;

    auto finishCommand = [&]() {
        if (command.args.empty())
            throw std::runtime_error("Empty pipeline stage");

        pipeline.stages.push_back(command);
        command = Command{};
    };

    auto finishPipeline = [&]() {
        finishCommand();

        auto& args = pipeline.stages.front().args;

        if (!args.empty() && args[0] == "timeout") {
            if (args.size() < 3)
                throw std::runtime_error(
                    "Usage: timeout SECONDS command"
                );

            size_t used = 0;
            unsigned long value = std::stoul(args[1], &used);

            if (used != args[1].size() ||
                value == 0 || value > 86400)
                throw std::runtime_error("Invalid timeout");

            pipeline.timeout = static_cast<unsigned>(value);
            args.erase(args.begin(), args.begin() + 2);
        }

        result.pipelines.push_back(pipeline);
        pipeline = Pipeline{};
    };

    for (size_t i = 0; i < tokens.size(); ++i) {
        const auto& token = tokens[i];

        if (!token.op) {
            command.args.push_back(token.text);
            continue;
        }

        if (token.text == "<" ||
            token.text == ">" ||
            token.text == ">>") {

            if (i + 1 >= tokens.size() ||
                tokens[i + 1].op)
                throw std::runtime_error(
                    "Redirection requires a filename"
                );

            const auto& filename = tokens[++i].text;

            if (filename.empty())
                throw std::runtime_error("Empty filename");

            if (token.text == "<") {
                command.input = filename;
            } else {
                command.output = filename;
                command.append = token.text == ">>";
            }

        } else if (token.text == "|") {
            finishCommand();

        } else if (token.text == ";" ||
                   token.text == "&&") {

            finishPipeline();

            pipeline.conditional = token.text == "&&";

            if (i + 1 == tokens.size()) {
                if (pipeline.conditional)
                    throw std::runtime_error(
                        "Missing command after &&"
                    );

                return result;
            }

        } else {
            throw std::runtime_error(
                "Use & only at the end of a command line"
            );
        }
    }

    finishPipeline();

    return result;
}
