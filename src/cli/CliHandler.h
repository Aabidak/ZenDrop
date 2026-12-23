#pragma once

#include <QStringList>

namespace zendrop {

class CliHandler {
public:
    static bool isCliCommand(const QStringList& args);
    static int run(int argc, char* argv[]);
};

} // namespace zendrop
