#include "file.hpp"
#include "log.hpp"
#include "pdf/pdf_header.hpp"
#include "utf8.hpp"

#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

enum class Command
{
    HELP,
    INFO,
};

struct CommandInfo
{
    const char* name;
    Command command;
    const char* usage;
};

constexpr CommandInfo COMMANDS[] = {
    { .name = "help", .command = Command::HELP, .usage = "help                show this text" },
    { .name = "info", .command = Command::INFO, .usage = "info <file.pdf>     PDF version" },
};

constexpr int EXIT_OK = 0;
constexpr int EXIT_FAILED = 1;

static bool find_command(std::string_view name, Command& command);
static int run_command(Command command, const std::vector<std::string>& args);
static int run_help();
static int run_info(const std::vector<std::string>& args);
static void print_usage();

int wmain(int argc, wchar_t** argv)
{
    log_init();

    std::vector<std::string> args;
    for (int i = 1; i < argc; i++)
    {
        std::string arg;
        if (!utf8_from_wide(argv[i], arg))
        {
            log_error("argument %d is not valid text", i);
            return EXIT_FAILED;
        }
        args.push_back(arg);
    }

    if (args.empty())
    {
        print_usage();
        return EXIT_FAILED;
    }

    Command command = Command::HELP;
    if (!find_command(args[0], command))
    {
        log_error("unknown command: %s", args[0].c_str());
        print_usage();
        return EXIT_FAILED;
    }

    args.erase(args.begin());
    return run_command(command, args);
}

static bool find_command(std::string_view name, Command& command)
{
    for (const CommandInfo& info : COMMANDS)
    {
        if (name == info.name)
        {
            command = info.command;
            return true;
        }
    }

    return false;
}

static int run_command(Command command, const std::vector<std::string>& args)
{
    switch (command)
    {
        case Command::HELP:
            return run_help();

        case Command::INFO:
            return run_info(args);
    }

    return EXIT_FAILED;
}

static int run_help()
{
    print_usage();
    return EXIT_OK;
}

static int run_info(const std::vector<std::string>& args)
{
    if (args.size() != 1)
    {
        log_error("usage: pdf info <file.pdf>");
        return EXIT_FAILED;
    }

    std::vector<uint8_t> data;
    if (!file_read_all(args[0], data))
    {
        return EXIT_FAILED;
    }

    PdfVersion version;
    if (!pdf_header_parse(data, version))
    {
        log_error("not a PDF (no %%PDF- header): %s", args[0].c_str());
        return EXIT_FAILED;
    }

    log_output("PDF %d.%d", version.major, version.minor);
    return EXIT_OK;
}

static void print_usage()
{
    log_info("usage: pdf <command> [arguments]");
    for (const CommandInfo& info : COMMANDS)
    {
        log_info("  %s", info.usage);
    }
}
