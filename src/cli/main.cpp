#include "cli/commands.hpp"
#include "log.hpp"
#include "utf8.hpp"
#include "version.hpp"

#include <string>
#include <string_view>
#include <vector>

enum class Command
{
    HELP,
    INFO,
    DUMP,
    ANNOTATE,
    RENDER,
    STAMP,
    SNAPSHOT,
    SAVE_STAMP,
    ADD_PAGE,
    EXPORT_STAMPS,
    IMPORT_STAMPS,
    TEST,
};

struct CommandInfo
{
    const char* name;
    Command command;
    const char* usage;
};

constexpr CommandInfo COMMANDS[] = {
    { .name = "help",
      .command = Command::HELP,
      .usage = "help                              show this text" },
    { .name = "info",
      .command = Command::INFO,
      .usage = "info <file.pdf>                   version, pages, sizes" },
    { .name = "dump",
      .command = Command::DUMP,
      .usage = "dump <file.pdf> [trailer | <number> [stream] | annots <page>]   objects as PDF "
               "syntax" },
    { .name = "annotate",
      .command = Command::ANNOTATE,
      .usage = "annotate <in.pdf> <out.pdf> [page]   copy with a test annotation appended" },
    { .name = "render",
      .command = Command::RENDER,
      .usage = "render <file.pdf> <page> <out.bmp> [dpi] [--no-annotations]   page to BMP" },
    { .name = "stamp",
      .command = Command::STAMP,
      .usage = "stamp <in.pdf> <out.pdf> <page> <x> <y> <stamp> | text \"...\"   add a stamp" },
    { .name = "snapshot",
      .command = Command::SNAPSHOT,
      .usage = "snapshot <from.pdf> <page> <x> <y> <width> <height> <in.pdf> <out.pdf> <page> "
               "<x> <y>   copy part of a page onto another as a snapshot stamp" },
    { .name = "save-stamp",
      .command = Command::SAVE_STAMP,
      .usage = "save-stamp <file.pdf> <page> <name> <annotation number>...   markups from a "
               "file become a stamp in the stamps file" },
    { .name = "add-page",
      .command = Command::ADD_PAGE,
      .usage = "add-page <in.pdf> <out.pdf> <after page>...   add blank pages, each after "
               "the page given (numbered as the pages are then)" },
    { .name = "export-stamps",
      .command = Command::EXPORT_STAMPS,
      .usage = "export-stamps <out.hanko-stamps> [stamp name]...   the stamps (all if none "
               "named) into one file" },
    { .name = "import-stamps",
      .command = Command::IMPORT_STAMPS,
      .usage = "import-stamps <file.hanko-stamps>   add its stamps; same names are replaced" },
    { .name = "test",
      .command = Command::TEST,
      .usage = "test                              run the built-in tests" },
};

static bool find_command(std::string_view name, Command& command);
static int run_command(Command command, const std::vector<std::string>& arguments);
static void print_usage();

int wmain(int argc, wchar_t** argv)
{
    log_init();

    std::vector<std::string> arguments;
    for (int i = 1; i < argc; i++)
    {
        std::string argument;
        if (!utf8_from_wide(argv[i], argument))
        {
            log_error("argument %d is not valid text", i);
            return EXIT_FAILED;
        }
        arguments.push_back(argument);
    }

    if (arguments.empty())
    {
        print_usage();
        return EXIT_FAILED;
    }

    Command command = Command::HELP;
    if (!find_command(arguments[0], command))
    {
        log_error("unknown command: %s", arguments[0].c_str());
        print_usage();
        return EXIT_FAILED;
    }

    arguments.erase(arguments.begin());
    return run_command(command, arguments);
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

static int run_command(Command command, const std::vector<std::string>& arguments)
{
    switch (command)
    {
        case Command::HELP:
            print_usage();
            return EXIT_OK;

        case Command::INFO:
            return command_info(arguments);

        case Command::DUMP:
            return command_dump(arguments);

        case Command::ANNOTATE:
            return command_annotate(arguments);

        case Command::RENDER:
            return command_render(arguments);

        case Command::STAMP:
            return command_stamp(arguments);

        case Command::SNAPSHOT:
            return command_snapshot(arguments);

        case Command::SAVE_STAMP:
            return command_save_stamp(arguments);

        case Command::ADD_PAGE:
            return command_add_page(arguments);

        case Command::EXPORT_STAMPS:
            return command_export_stamps(arguments);

        case Command::IMPORT_STAMPS:
            return command_import_stamps(arguments);

        case Command::TEST:
            return command_test(arguments);
    }

    return EXIT_FAILED;
}

static void print_usage()
{
    log_info(APP_NAME_TEXT " " VERSION_TEXT " command line");
    log_info("usage: hanko-cli <command> [arguments]");
    for (const CommandInfo& info : COMMANDS)
    {
        log_info("  %s", info.usage);
    }
}
